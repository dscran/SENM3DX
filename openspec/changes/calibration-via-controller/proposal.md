# Proposal

## Why

The calibration block format exists (`sensor-calibration-block`), but writing a block so far needs a separate Raspberry Pi wired to the sensor. Calibration at a few selected fields only needs averaged raw readings and a block write, both of which the controller can do over the serial protocol from `serial-interface`. Writing through the controller removes the second setup and lets the calibration rig (Tango/Sardana, also used for other sensors) treat the controller as an ordinary instrument. This is still early development, so relaxing the read-only rule (v1 design D3) is acceptable.

## What Changes

- The controller may write the calibration block to the sensor EEPROM, over USB serial only: not from EtherCAT, not from the front panel.
- **BREAKING** for the v1 write restriction: the sensor driver gains one EEPROM write path, restricted by an address whitelist to the block region 0x180-0x1F7 plus the ASIC checksum byte 0x1FF. The Senis configuration (0x100-0x17F), chip ID (0x1F8-0x1FD) and key (0x1FE) stay unreachable.
- Two-phase write, extending the `serial-interface` protocol:
  - `CAL:STAGE <120 hex digits>`: the firmware parses the block with its own reader and refuses anything that is not a valid v1 block (magic, version, length, CRC). Nothing is written.
  - `CAL:COMMIT <crc>`: writes exactly the staged block; the CRC echo guards against a stale or garbled stage.
  - `CAL:STATE?`: progress and result (`writing n/61`, `done verify=ok`, errors).
- Write mechanics: one byte per acquisition cycle, busy-aware state machine in the acquisition task; bytes already holding the target value are skipped (EEPROM wear, idempotent retries); block bytes first, ASIC checksum byte last; full read-back verification; samples marked not valid while writing (sample counter continues); afterwards a full re-identification reloads the coefficients.
- ASIC checksum rule: sum of all 256 bytes = 0 mod 256, computed as `-sum & 0xFF` (not the datasheet's `256 - sum % 256`); key 0x1FE kept as it is.
- Host-side obligation (documented, not enforceable by the firmware): read and save the full 256-byte EEPROM image (`EEPROM? 0x100 256`) before every write.

## Decisions carried over from exploration (2026-12-05)

- **Accuracy goal: 2 mT + 5 %.** Against the datasheet and the reference sensor this means: sensitivities must be calibrated (nominal is off by 8-10 %), offsets at G150 and G15 must be calibrated (up to 2.5 mT and 25 mT on the reference sensor), offsets at G3000/G1500 are within budget even nominally. Non-linearity (< 1 %), sensitivity temperature coefficient (< 100 ppm/degC) and the earth's field are negligible. Block v1 (offset and sensitivity per axis and gain) is sufficient; no cross-axis terms.
- **Procedure (rig, outside this repo):** offsets measured away from magnets in the ambient field; sensitivities with an iron-core electromagnet and a reference teslameter, axis by axis, a few fields per gain and polarity. The coil current is not used as the field reference (remanence, hysteresis). Selected-field calibration runs through the controller (`MEAS?` + block write); characterisation scans (linearity, temperature) run in Tango/Sardana.
- **The fit uses raw counts**, never the controller's mT values (those already contain the old calibration).
- **The Senis library is reference documentation only**; nothing is reused or ported from it. Everything is implemented from the datasheet and our specs.
- **Python code:** a separate calibration repository holding its own copy of the block format was rejected (option A). Block encoding, CRC, ASIC checksum and the test vectors (today's `test/vectors/calblock/generate.py`) stay in this repository as the reference implementation; generic rig code (Tango devices, Sardana macros) lives in separate repositories.
- **Writing is serial-only**, and this change comes after `serial-interface`.

## Preconditions

- **ASIC checksum finding:** the bench sensor reports the EEPROM checksum error (STATUS bit 0) before anything was written. The v1 EEPROM dump (`senm3dx-controller-v1` task 9.8) must show whether the sum of the 256 bytes, the key, or our checksum rule explains it, and what the ASIC does when the checksum is wrong, before any write is implemented.
- `senm3dx-controller-v1` archived (including tasks 9.8 and 9.9), then `serial-interface` implemented and archived.

## Open Questions

- Python layout in this repo: promote `generate.py` into an importable package (encode/decode, CRC, ASIC checksum, sensor model and fit, vectors; option C) or also host a calibration application here (option B)?
- Chip ID: the bench sensor's chip ID (0x1F8-0x1FD) reads all zero. Should the controller be able to write an ID (outside the whitelist above), or is the ID left to the sensor supplier?
- Does v1 task 9.2 (calibration block end-to-end via Raspberry Pi) become obsolete and move into this change, using the controller as writer?
- Should a write require a sensor whose ASIC EEPROM is valid (STATUS bits 0/1 clear), given the finding above?

## Capabilities

### New Capabilities

- None.

### Modified Capabilities

- `sensor-interface`: the write restriction allows the calibration block region and the checksum byte via the whitelisted EEPROM write path; the "no EEPROM writes" scenario is replaced by "no EEPROM writes outside the whitelist and without an explicit committed request".
- `sensor-calibration-block`: the controller becomes a writer and takes on the writer obligations (checksum update, key preserved, region bounds).
- `serial-interface`: `CAL:STAGE`, `CAL:COMMIT`, `CAL:STATE?`; the requirement "No sensor writes except gain and channel enable" is extended by the calibration write.

(These capabilities exist only in unarchived changes so far; the deltas are written once `senm3dx-controller-v1` and `serial-interface` are archived.)

## Impact

- **Code**: `lib/senm3dx` (whitelisted EEPROM write, write state machine, fake-sensor support for writes and checksum), `src/acquisition.cpp` (write requests), serial command module (CAL: verbs), `lib/calblock` (staging validation reuses the parser).
- **Verification**: v1 check B6 (write frames = 0) becomes "0 unless a calibration write was committed"; new on-target check: write a test block, power-cycle the sensor, STATUS bits 0/1 clear, CalValid, restore the backup.
- **Docs**: `docs/calibration-block.md` (controller as writer, backup procedure), `docs/serial-protocol.md`.
- **Python**: block encoder and checksum in this repo (layout open, see above).
