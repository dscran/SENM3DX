# Tasks

## 1. Protocol core (`lib/serial_proto`, pure)

- [ ] 1.1 Create `lib/serial_proto` with the line tokenizer and request parser (design S1, S5): LF termination with CR ignored, 255-character limit, case-insensitive keywords, decimal and `0x` numbers, argument ranges (`MEAS?` 1-10000, `GAIN` axis X/Y/Z and code 0-3, `CHEN` mask 0-7, `EEPROM?` range inside 0x100-0x1FF), `DBG:` verbs only when compiled with `SENM3DX_DEBUG`; verify host tests for every scenario of the "Line framing" requirement, each error code, and that a release-configured parser rejects `DBG:STATS` with `unknown_command`
- [ ] 1.2 Add response formatting helpers: `OK`/`ERR <code>` terminal lines, `key=value` payloads, hex strings, `nan` for non-finite values, and a guard that data lines never start with `OK`, `ERR` or `#`; verify host tests

## 2. Measurement and EEPROM reads (pure parts + acquisition task)

- [ ] 2.1 Implement `MeasureAccumulator` in `lib/conversion` (design S3): int64 sums and uint64 sums of squares for X, Y, Z, T over valid samples, valid and per-axis overrange counts, start state, end reasons (`done`, `state_changed`, `sensor_lost` with the sample count), and the statistics function computing mean, std, mT/degC and std in mT from the sums and the carried coefficients; verify host tests: constant input -> std 0, known two-value sequence -> exact mean/std, invalid samples excluded but counted in n, 3 invalid of 1000 -> `valid=997` and no error, valid=0 -> `nan`, loss after 400 samples -> `sensor_lost` with n=400, disabled axis -> field `nan`, mT mean equals conversion of the raw mean, gain change -> `state_changed`, 10000 samples at 65535 without overflow
- [ ] 2.2 Generalise the v1 9.8 EEPROM dump into `EepromReader` (addr, len; one busy-aware single-byte read per cycle; operational only); verify host tests with the fake sensor: bytes match, no write frame, busy cycles skipped, abort on loss of the operational state
- [ ] 2.3 Add the service request (depth 2) and service result (depth 1) queues and handle `Measure`, `ReadEeprom` and `Cancel` in the acquisition task as state machines, results tagged with the request id (design S2); verify `pio run -e esp32 -e esp32_debug` builds with no warnings and, by review/grep, that the acquisition-task code adds no `Serial`, `printf`, heap use or float formatting (v1 D12)
- [ ] 2.4 Add `Source::kSerial` to the arbiter: serial `GAIN`/`CHEN` commands report their outcome (tag, error, read-back state) as a service result instead of counting panel errors; verify host tests for a serial command after a PLC command (last writer wins), a rejected command (gain code or not operational) and a read-back mismatch

## 3. Serial port in the UI task (release commands)

- [ ] 3.1 Move `Serial.setTxBufferSize(2048)` and `Serial.begin()` to the start of the UI task, print the `# SENM3Dx controller <version>, reset reason: <reason>` banner there, and log setup failures (display, EasyCAT) after it (design S6); verify on target with `esp_intr_dump()` in a debug print that the UART interrupt is on core 1 before and on core 0 after the change, and that the banner appears
- [ ] 3.2 Implement `src/serial_port.*`: line assembly, dispatch via the parser, the running-request state machine with `ERR busy` and `ABORT` handling, and the output policy (responses always written, `#` lines only with 768 bytes left, dropped log lines counted); route the debug-ring drain and button logs through it as `#` lines; verify on target that `*IDN?` answers one `OK` line, that a log line arriving during `MEAS? 5000` is a separate `#` line, and that `STAT?` during `MEAS? 5000` gets `ERR busy`
- [ ] 3.3 Implement `*IDN?`, `HELP?` and `STAT?` from the snapshot; verify on target that `STAT?` reflects a PLC gain change and that `HELP?` in the release build lists no `DBG:` command
- [ ] 3.4 Implement `MEAS? <n>` with the statistics of 2.1; verify on target: `MEAS? 1000` at a fixed field returns `n=1000 valid=1000` after ~1 s and its mT means agree with the FIELD page; a gain change by panel during `MEAS? 5000` gives `ERR state_changed`; `ABORT` during `MEAS? 10000` gives `ERR aborted` then `OK`; `MEAS? 100` without sensor gives `ERR not_operational`; `DBG:FAULT FRAMES ON` during `MEAS? 5000` (debug build) gives a `#` loss line and `ERR sensor_lost n=<count>`
- [ ] 3.5 Implement `GAIN` and `CHEN`; verify on target: `GAIN Y 3` answers with the read-back state and TwinCAT shows GainY 3; a following PLC command wins; `GAIN X 5` gives `ERR invalid_argument`; `CHEN 7` without sensor gives `ERR not_operational`
- [ ] 3.6 Implement `EEPROM?` and `CAL?`; verify on target that `EEPROM? 0x100 256` returns 512 hex digits whose sum matches `sum=`, that `CAL?` reports the block bytes and status, that `EEPROM? 0x1F0 32` gives `ERR invalid_argument`, and with `DBG:CHECK B6` (debug build) that no write frame was issued
- [ ] 3.7 Document the protocol in `docs/serial-protocol.md` (framing, response structure, `#` lines, every command with an example, error codes, host notes: open the port with DTR/RTS deasserted, resync with empty line + `*IDN?`) and link it from `README.md`; verify every example in the document by running it on target and comparing the response format

## 4. Debug verbs and check suite (debug build)

- [ ] 4.1 Replace `src/debug_console.*` with `src/debug_verbs.*`: `DBG:INFO`, `DBG:STATS`, `DBG:RAW`, `DBG:BUTTONS`, `DBG:EEPROM` (formatted dump via `EepromReader`), `DBG:FAULT FRAMES ON|OFF`, `DBG:FAULT HANG`; remove the single-key handling and the global tightened-threshold toggle; verify on target that each verb answers with data lines and a terminal `OK`, and that `DBG:FAULT HANG` resets the controller within 1 s
- [ ] 4.2 Implement `DBG:CHECK <id> [TIGHT]` for B6, B3 (operational burst max <= 200 us), A4 (operational cycle max <= 800 us), A1 (with A3), A5 and A7, with the threshold table of design S7 in one place; verify host tests for the threshold judgement (normal and `TIGHT` values) and on target that each check passes normally and B3, A4, A1 and A7 fail with `TIGHT`
- [ ] 4.3 Implement `DBG:SUITE [TIGHT]` (IDN/INFO, B6, B3, A4, A1/A3, A5, A7, STATS, `OK pass= fail=`), `ERR not_operational` without a sensor, and `ABORT` switching fault injection off and restoring the panel page; verify on target `OK pass=7 fail=0` on the bench, `fail>=1` with `TIGHT`, and an `ABORT` during the A1 window
- [ ] 4.4 Rewrite the debug parts of `README.md`, the `platformio.ini` comment and `docs/verification.md` (keys -> verbs, `DBG:SUITE` as the procedure for B3, B6, A1, A3, A4, A5, A7, thresholds table); verify every documented command runs as written on target

## 5. Integration

- [ ] 5.1 Serial load test (spec: serial independent of acquisition and display): a host script alternates `STAT?` and `MEAS? 100` for 60 s while `DBG:CHECK A1` runs in between; verify A1/A3 pass with 0 overruns and the display at 10 Hz, and record the result in `docs/verification.md`
- [ ] 5.2 Run `pio test -e native` and build `esp32` and `esp32_debug` with `-Wall -Wextra`; verify all host tests pass, no warnings, and the release map file contains no `DBG:` handling (no `debug_verbs` symbols)

## Workflow follow-up

- Implementation can start once `senm3dx-controller-v1` task 9.8 is done. Archive `senm3dx-controller-v1` before archiving this change, so that its capability specs exist under `openspec/specs/`.
- After archiving this change, start `calibration-via-controller` (serial-only calibration block write with staging and CRC-confirmed commit).
