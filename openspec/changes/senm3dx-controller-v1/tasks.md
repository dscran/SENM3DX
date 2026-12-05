# Tasks

## 1. Project setup (PlatformIO)

- [x] 1.1 Use PlatformIO from the conda env `senm3dx-dev` (PlatformIO Core 6.2.0, `~/miniforge3/envs/senm3dx-dev/bin/pio`); document activating the env in `README.md` (see 1.8) and verify `pio --version` runs inside the activated env
- [x] 1.2 Create `platformio.ini` with a pinned `espressif32` platform, `board = esp32dev`, Arduino framework (`env:esp32`) and a `native` environment with Unity (`env:native`); verify `pio run -e esp32` builds a minimal `src/main.cpp` and `pio test -e native` runs one trivial passing test
- [x] 1.3 Add pinned `lib_deps` for Adafruit SSD1306 / GFX / BusIO; vendor EasyCAT V2.1 into `lib/EasyCAT/` from `~/Documents/src/arduino/EasyCAT/EasyCAT_2.1.zip` (library files only, without `examples/`), noting the version and source in a README there; verify `pio run -e esp32` compiles a translation unit that includes `EasyCAT.h` with `CUSTOM` defined, and that only one translation unit includes it (the library is header-only)
- [x] 1.4 Create the module skeleton from design D9 (`lib/senm3dx`, `lib/calblock`, `lib/conversion`, `lib/arbiter`, `lib/ecat_pdo`, `lib/ui`, `test/`, `esi/`, `docs/`); configure the `native` env to build only the pure modules; verify both environments still build
- [x] 1.5 Generate `compile_commands.json` (`pio run -t compiledb`) and replace the hand-written `.clangd` include paths with it; verify clangd resolves `Arduino.h` and `freertos/FreeRTOS.h` in `src/main.cpp`
- [ ] 1.6 Add a pre-build script that injects `FW_VERSION` from `git describe --always --dirty`; verify the string appears in the build output and in a test print on the serial monitor
- [ ] 1.7 Hardware bring-up check for strapping pins (GPIO 2, 12, 15): with sensor, level shifter and buttons connected, flash and power-cycle the board 5 times; verify it boots every time and upload works without disconnecting anything; if not, record the failure and remap pins before continuing
- [ ] 1.8 Rewrite `README.md` with hardware overview and build/flash/test commands; verify each documented command runs as written

## 2. Calibration block (`lib/calblock`, pure)

- [x] 2.1 Create shared test vectors in `test/vectors/calblock/`: a valid v1 block built from the Senis `calibration.cfg` values, an erased block (all 0x00), a block with one flipped byte, a version-2 block, and a block declaring length 121, each as `.bin` plus a `.json` with the expected classification and decoded values; verify the files exist and the valid block's CRC matches an independent Python computation (`binascii.crc_hqx(data, 0xFFFF)`)
- [x] 2.2 Implement CRC-16/CCITT-FALSE; verify a unit test gives 0x29B1 for ASCII "123456789"
- [x] 2.3 Implement block parsing and classification (valid / absent / corrupt) with little-endian decoding of date, offsets, sensitivities and temperature fields; verify unit tests covering every scenario in `specs/sensor-calibration-block/spec.md` (offset index at byte 20, sens 8300 for 1083 counts/mT, temp 19902 / 17261, erased -> absent, flipped byte -> corrupt, version 2 -> corrupt, length 121 -> corrupt) and all vector files
- [x] 2.4 Write `docs/calibration-block.md` for the calibration project: layout table, encoding formulas, CRC parameters with a Python snippet, writer obligations (ASIC checksum/key update, back up EEPROM first), and the vector files; verify the Python snippet reproduces the CRC of the valid vector

## 3. Field conversion (`lib/conversion`, pure)

- [x] 3.1 Implement the coefficient table built from a valid calibration block or from nominal fallbacks (offset 0; 1000/550/60/6 counts/mT; 19913 counts at 0 degC, 168 counts/degC), carrying the calibration status; verify unit tests for valid, absent and corrupt inputs
- [x] 3.2 Implement per-sample conversion: field per axis using the active gain, temperature, NaN for disabled axes and for non-valid samples, overrange flags with the D7 thresholds kept in one constants header; verify unit tests reproducing every scenario in `specs/field-conversion/spec.md` (33811 -> 1.000 mT, 32774 at G15 -> 1.0 mT, 23777 -> 23.0 degC, 65535 -> overrange and still valid, mid-scale -> no overrange)

## 4. Sensor driver (`lib/senm3dx`)

- [x] 4.1 Implement pure frame helpers: burst-frame decoding (STATUS + 4 x uint16 LSB-first in X, Z, Y, T chip order mapped to logical X, Y, Z), EEPROM 0xA5 acknowledge scan (max 16 bytes), read-modify-write byte computation for G_CTRL bits 1:0 and CHANNEL_CTRL bits 0-2 with bit 3 forced on; verify host unit tests including "other bits preserved" and "temperature stays enabled"
- [ ] 4.2 Implement the HSPI transport (mode 1, 7.8 MHz, CS 15): burst read, register read, single-byte EEPROM read; expose only `setGain` and `setChannelEnable` as write operations, each followed by read-back; verify on target that a burst read returns plausible values and takes less than 30 us, and verify by `grep` that the firmware source contains no EEPROM write command (0x01 command byte) and no generic register write
- [ ] 4.3 Implement the read-only probe (status bits 7:6 zero, no all-0x00/0xFF frames, consistent repeated config reads) and the identification sequence (chip ID 0x1F8-0x1FD, status bits 0/1, calibration block 0x180-0x1BB) as a state machine advanced once per cycle; verify host tests for the plausibility rules and, on target, that startup with no sensor (connected with power off) reports absent without any write, and startup with a sensor succeeds; record whether a non-zero chip ID is present on the actual sensor
- [ ] 4.4 Implement loss detection (10 consecutive implausible samples -> lost, data invalid) and re-probe at least once per second with full re-identification; verify host tests with simulated frame sequences and, on target, with a debug-build fault-injection flag that forces implausible frames
- [x] 4.5 Document operating conditions in `README.md` (sensor must only be connected or disconnected with the controller unpowered; no hot-plug); verify the section exists and matches the spec wording

## 5. Command arbitration (`lib/arbiter`, pure)

- [x] 5.1 Implement normalised commands: absolute PLC commands with gain and channel-enable masks, relative panel `CycleGain(axis)` resolved against the current sensor state (G3000 -> G1500 -> G150 -> G15 -> OFF -> G3000, OFF via channel enable), validation (gain code > 3 or sensor not operational -> whole command rejected); verify unit tests for the cycle, rejection, and "panel after PLC" ordering
- [x] 5.2 Implement the gain-switch state machine (wait busy clear -> write -> wait busy -> first fresh sample) with 50 ms timeout, data-invalid window, and deferral of same-axis commands until the switch completes; verify unit tests: busy clears after 5 ms, busy stuck > 50 ms -> error and no write, two panel presses 200 ms apart from G3000 -> G150, samples invalid exactly during the window
- [x] 5.3 Implement state mirroring: read-back mismatch -> command error with read-back value reported, periodic (>= 10 Hz) refresh adopting externally changed values; verify unit tests for "write verified by read-back" and "state changed outside the controller"

## 6. EtherCAT interface (`lib/ecat_pdo`, EasyCAT)

- [x] 6.1 In Easy Configurator V4.3 (Windows VM), define the 33-byte input and 6-byte output PDOs exactly as in `specs/ethercat-interface/spec.md`; commit the project file and the three generated files under `esi/` (`.h` for the firmware, `.bin` for the EasyCAT EEPROM, `.xml` ESI for TwinCAT); verify with `static_assert` on `sizeof` and `offsetof` of every field against the spec tables
- [ ] 6.2 Load the generated `.bin` into the EasyCAT board's EEPROM with Easy Configurator; verify by reading the EEPROM back (or TwinCAT online scan) that the device reports the new PDO sizes 33/6
- [x] 6.3 Implement pure PDO packing (fields, NaN rules, DeviceFlags bits 0-7) and the handshake logic (apply on CmdCounter != CmdAck in OP only, CmdMask selection, CmdAck after outcome, baseline on OP entry, CmdError set/clear, outputs ignored outside OP); verify unit tests for every scenario in the ethercat spec (set GainY only, unchanged counter keeps panel setting, PLC restart with counter 17, invalid gain code 5, next good command, panel after PLC, sensor lost flags, sensor without calibration flags)
- [ ] 6.4 Integrate EasyCAT in CUSTOM mode on VSPI (CS 5) inside the acquisition task; verify on target that TwinCAT reaches OP with the imported ESI, all input variables update, and measure `MainTask()` duration (record the value in `design.md` under the EasyCAT risk)
- [ ] 6.5 Write `docs/twincat-integration.md`: ESI import, variable list, command handshake procedure (set values and mask, increment counter, wait for CmdAck, check CmdError), counter-stagnation fault rule (20 cycles), NaN and DataValid handling; verify by performing the documented gain-change procedure from a TwinCAT test program

## 7. Acquisition task and tasking

- [ ] 7.1 Implement the 1 ms hardware timer interrupt registered from the acquisition task on core 1 (IRAM handler, `vTaskNotifyGiveFromISR` only), the acquisition task at highest priority, counted notifications feeding the overrun counter, and cycle-time measurement; verify on target that 10 s of operation yields 10000 +/- 10 samples with 0 overruns
- [ ] 7.2 Implement the acquisition cycle per design D1 (burst read, plausibility, convert, envelope accumulate, PDO pack, MainTask, outputs, command queue drain, 10 Hz read-back, snapshot via `xQueueOverwrite`) and the envelope closing every 100 cycles with sequence number and empty flag (pure part in `lib/conversion` or `lib/arbiter`); verify host tests for envelope min/max, exclusion of invalid samples and the empty flag, and on target that the snapshot updates at 1 kHz
- [ ] 7.3 Implement the command queue (depth 8, drop newest when full, drop counter) from UI to acquisition task; verify on target by pressing buttons rapidly that the drop counter stays 0 in normal use and that a forced full queue increments it
- [ ] 7.4 Subscribe the acquisition task to the task watchdog (~100 ms); verify with a debug-build fault injection (infinite loop in the acquisition task) that SampleCounter stops in TwinCAT and the controller resets within 1 s
- [x] 7.5 Implement the lock-free single-producer debug ring buffer drained to Serial by the UI task; verify host unit tests for wrap-around and overflow, and verify by review/grep that the acquisition task code uses no `malloc`/`new`/`String`, `Serial`, `printf` or float formatting (design D12)

## 8. Front panel (`lib/ui`, UI task on core 0)

- [x] 8.1 Implement pure button edge detection and debouncing (one action per press, no repeat on hold, presses 200 ms apart both registered) for active-low buttons on GPIO 4 (axis), 17 (gain), 2 (page); verify unit tests for bounce, 3 s hold, and two presses 200 ms apart
- [ ] 8.2 Implement the UI task on core 0 (8 KB stack, 10 ms button polling, 10 Hz rendering, snapshot via `xQueuePeek`, SSD1306 at 400 kHz I2C); axis button and page button handled locally, gain button posts `CycleGain`; verify on target that the display refreshes at 10 Hz while the overrun counter stays 0, and that a PLC gain change appears within 200 ms
- [ ] 8.3 Implement FIELD and RAW pages with pure formatting helpers (decimals 3/2/2/1 for gain codes 0-3, G3000/G1500/G150/G15 labels, overrange marker, dashes when invalid, `off` for disabled axes, NO SENSOR screen, EtherCAT state and calibration status); verify unit tests (1234.56 mT at G15 -> "+1234.6") and visual check on target for each state
- [ ] 8.4 Implement the PLOT page: 120-column envelope ring buffer, empty columns for skipped envelope sequence numbers and invalid intervals, fixed full scale per gain (+/-20/40/400/4000 mT) with clipping, clear on axis or gain change, header with axis, gain and value, `off` display; verify unit tests for ring buffer, sequence-gap handling and pixel scaling, and on target that a short magnet swipe shows as a spike
- [ ] 8.5 Implement the INFO page (chip ID, calibration status and date as YYYY-MM-DD, ASIC EEPROM status, EtherCAT state, measured acquisition rate, firmware version, overruns, max cycle time in us, dropped commands, stack high-water marks during development); verify a unit test for days-since-epoch to date conversion and visual check on target
- [ ] 8.6 Ensure axis and gain buttons have no effect on the INFO page and while the sensor is not operational; verify on target

## 9. Integration and hardware verification

- [x] 9.1 Wire `src/main.cpp` (init order: display, EasyCAT, sensor bus, queues, tasks) and remove the legacy `SENM3DX.ino`, `SenisM3Dx.h/.cpp` and the old root-level `EtherCAT_interface.h`; verify `pio run -e esp32` builds with `-Wall` and no warnings, and `pio test -e native` passes
- [ ] 9.2 Calibration block end-to-end on one sensor using the Raspberry Pi and the Senis library: back up the full EEPROM, write the valid test vector at 0x180 and update the ASIC checksum, power-cycle the sensor; verify the controller reports CalValid, applies the coefficients (spot check against expected mT), and the sensor status reports no EEPROM checksum error or invalid key; restore the backup afterwards if desired
- [ ] 9.3 Run and record a hardware verification checklist in `docs/verification.md` mapping to the spec scenarios: 1 kHz rate over 10 s; gain change gap visible in the PLC log with continuing SampleCounter; last-writer-wins between panel and PLC; EtherCAT cable removal with panel still working; power-up adopts the sensor's own gain; startup without sensor; OFF cycling with NaN in the PLC; overrange flag with a strong magnet; verify every item is marked passed or has a recorded follow-up

## Workflow follow-up

- Archive the change with `/opsx:archive` once all tasks are complete and the verification checklist has passed.
- After archive, check that the five capability specs exist under `openspec/specs/`.
