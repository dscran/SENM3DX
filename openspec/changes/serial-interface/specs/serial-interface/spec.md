# Spec Delta

## Purpose

Defines the USB serial protocol of the controller: a line-based request/response interface for scripts and humans to read status and averaged measurements, set gain and channel enable, read the sensor EEPROM, and, in the debug build, run verification checks.

## ADDED Requirements

### Requirement: Line framing
Requests SHALL be ASCII lines terminated by LF; a CR before the LF SHALL be ignored. Command keywords SHALL be case-insensitive and arguments separated by spaces. Numeric arguments SHALL accept decimal and `0x` hexadecimal. A request longer than 255 characters SHALL be discarded and answered with an error.

#### Scenario: Lower case with CRLF
- **WHEN** the host sends `stat?` followed by CR LF
- **THEN** the controller answers as for `STAT?`

#### Scenario: Overlong line
- **WHEN** the host sends a line of 300 characters
- **THEN** the controller answers `ERR line_too_long` and handles the next line normally

### Requirement: Response structure
Every request SHALL be answered by zero or more data lines followed by exactly one terminal line that starts with `OK` or `ERR <code>`. Payload values SHALL be given as `key=value` pairs separated by spaces. Data lines SHALL NOT start with `OK`, `ERR` or `#`.

#### Scenario: Single-line response
- **WHEN** the host sends `*IDN?`
- **THEN** exactly one line is returned, starting with `OK`

#### Scenario: Unknown command
- **WHEN** the host sends `FOO`
- **THEN** the controller answers `ERR unknown_command`

#### Scenario: Invalid argument
- **WHEN** the host sends `MEAS? abc`
- **THEN** the controller answers a line starting with `ERR invalid_argument`

### Requirement: Unsolicited output
Every line the controller sends that is not part of a response (startup banner, log and debug messages) SHALL start with `#`, and SHALL never be inserted into the middle of a response line. Output from before the firmware starts (boot ROM, libraries during startup) is exempt.

#### Scenario: Log line during a measurement
- **WHEN** the sensor is reported lost while a host waits for a response
- **THEN** the log line starts with `#` and the response follows as a separate line

#### Scenario: Startup banner
- **WHEN** the controller starts
- **THEN** it sends a line starting with `# SENM3Dx controller` with the firmware version and reset reason

### Requirement: One request at a time
The controller SHALL process one request at a time. A request received while another is still being processed SHALL be answered with `ERR busy` and otherwise ignored, except `ABORT`.

#### Scenario: Status during a measurement
- **WHEN** the host sends `STAT?` while a `MEAS? 5000` is running
- **THEN** the controller answers `ERR busy` and the measurement continues

### Requirement: Abort
`ABORT` SHALL end the running request, which then answers `ERR aborted`, followed by `OK` for the `ABORT` itself. A running gain or channel change SHALL still be completed by the controller. With no request running, `ABORT` SHALL answer `OK`.

#### Scenario: Abort a long measurement
- **WHEN** the host sends `ABORT` while a `MEAS? 10000` is running
- **THEN** the controller answers `ERR aborted` for the measurement, then `OK`

### Requirement: Identification
`*IDN?` SHALL answer `OK` with the model name, the firmware version and the sensor chip ID.

#### Scenario: Identify
- **WHEN** the host sends `*IDN?`
- **THEN** the response contains `model=SENM3DX`, `fw=<firmware version>` and `chip=<12 hex digits>`

### Requirement: Command list
`HELP?` SHALL list the commands available in the running build as data lines, followed by `OK`.

#### Scenario: Release build help
- **WHEN** the host sends `HELP?` to a release build
- **THEN** the listed commands contain no `DBG:` command

### Requirement: Status
`STAT?` SHALL answer with the sensor link state, gain code per axis, channel-enable mask, calibration status and date, ASIC EEPROM status, sensor STATUS register, EtherCAT state, DeviceFlags, sample counter, overrun counts (sensor operational, and other states), dropped panel commands and dropped log lines, all as reported at the time of the request.

#### Scenario: Status after a PLC gain change
- **WHEN** the PLC has set GainY to 2 and the host sends `STAT?`
- **THEN** the response contains `gain=<x>,2,<z>`

### Requirement: Averaged measurement
`MEAS? <n>` SHALL acquire the next n samples (1 to 10000) and answer with the number of samples, the number of valid samples and, per axis and for temperature, the mean and standard deviation of the valid samples in raw counts and in mT or degC, the per-axis overrange counts, and the gain, channel and calibration state used.

#### Scenario: Measurement at a fixed field
- **WHEN** the sensor is operational, no command changes its state, and the host sends `MEAS? 1000`
- **THEN** after about 1 s the controller answers `OK` with `n=1000`, `valid=1000` and mean and standard deviation per axis in raw counts and mT

#### Scenario: Converted mean matches raw mean
- **WHEN** a measurement is taken with the active calibration coefficients
- **THEN** each mT mean equals the conversion of the raw-count mean with those coefficients

#### Scenario: Out of range
- **WHEN** the host sends `MEAS? 0` or `MEAS? 10001`
- **THEN** the controller answers a line starting with `ERR invalid_argument`

### Requirement: Measurement excludes invalid samples
Samples not marked valid (for example during a gain switch) SHALL be counted in `n` but excluded from all means and standard deviations. If no sample is valid, the means and standard deviations SHALL be reported as `nan`. Overrange samples SHALL be included in the means and counted per axis.

#### Scenario: Short glitch
- **WHEN** 3 consecutive bursts of a `MEAS? 1000` are implausible and the sensor stays operational
- **THEN** the controller answers `OK` with `n=1000` and `valid=997`; judging whether that is acceptable is left to the host

#### Scenario: Saturated axis
- **WHEN** axis X is saturated for 10 of 1000 samples
- **THEN** the response contains `ox=10` and the X mean includes those samples

### Requirement: Measurement disabled axis
For a disabled axis, the measurement SHALL report its raw values as read (0) and its field mean and standard deviation as `nan`.

#### Scenario: Axis off
- **WHEN** axis Z is disabled and the host sends `MEAS? 100`
- **THEN** the response reports the Z field mean as `nan` and the temperature normally

### Requirement: Measurement state consistency
A measurement SHALL be answered with `ERR state_changed` if the gain or channel-enable state changes before it completes, with `ERR not_operational` if the sensor is not operational when it starts, and with `ERR sensor_lost n=<samples so far>` if the sensor is lost before it completes. Partial results SHALL NOT be reported.

#### Scenario: Panel changes gain during a measurement
- **WHEN** the gain button is pressed while a `MEAS? 5000` is running
- **THEN** the controller answers `ERR state_changed`

#### Scenario: No sensor
- **WHEN** the host sends `MEAS? 100` while the sensor is absent
- **THEN** the controller answers `ERR not_operational`

#### Scenario: Sensor lost during a measurement
- **WHEN** the sensor is reported lost after 400 samples of a `MEAS? 1000`
- **THEN** a `#` line reports the loss and the controller answers `ERR sensor_lost n=400` without measurement values

### Requirement: Gain and channel commands
`GAIN <axis> <code>` (axis X, Y or Z, code 0-3) and `CHEN <mask>` (bits 0-2 for X, Y, Z) SHALL be applied with the same rules and authority as PLC commands, in order of arrival together with panel and PLC commands. The response SHALL follow once the change is complete, reporting the read-back state.

#### Scenario: Set gain
- **WHEN** the host sends `GAIN Y 3`
- **THEN** the Y gain is changed, the controller answers `OK` with `gain=<x>,3,<z>`, and the EtherCAT input GainY reads 3

#### Scenario: Last writer wins
- **WHEN** the host sets `GAIN Z 2` and afterwards the PLC sets GainZ to 1
- **THEN** GainZ is 1

#### Scenario: Invalid gain code
- **WHEN** the host sends `GAIN X 5`
- **THEN** nothing is changed and the controller answers a line starting with `ERR invalid_argument`

#### Scenario: Change fails
- **WHEN** a gain change times out on the busy flag or its read-back differs
- **THEN** the controller answers `ERR command_failed` with the read-back state

#### Scenario: No sensor
- **WHEN** the host sends `CHEN 7` while the sensor is not operational
- **THEN** nothing is changed and the controller answers `ERR not_operational`

### Requirement: EEPROM read
`EEPROM? <addr> <len>` SHALL read `len` bytes of the sensor EEPROM starting at `addr` (datasheet numbering 0x100-0x1FF, range within the EEPROM) and answer `OK` with the address, length, the bytes as one hex string, and their sum modulo 256. It SHALL only read; it requires an operational sensor.

#### Scenario: Full dump
- **WHEN** the host sends `EEPROM? 0x100 256`
- **THEN** the controller answers `OK addr=0x100 len=256 data=<512 hex digits> sum=<2 hex digits>`

#### Scenario: Range beyond the EEPROM
- **WHEN** the host sends `EEPROM? 0x1F0 32`
- **THEN** the controller answers a line starting with `ERR invalid_argument`

### Requirement: Calibration block read
`CAL?` SHALL answer with the calibration block bytes as stored in the sensor EEPROM (0x180, 60 bytes, as hex), the calibration status (valid, absent, corrupt) and, if valid, the calibration date.

#### Scenario: Valid block
- **WHEN** the sensor holds a valid block dated 2026-11-12 and the host sends `CAL?`
- **THEN** the response contains `status=valid`, `date=2026-11-12` and `block=<120 hex digits>`

### Requirement: No sensor writes except gain and channel enable
No serial command SHALL write the sensor EEPROM or any sensor register other than through the gain and channel commands.

#### Scenario: Startup and read commands
- **WHEN** a host sends every command except `GAIN` and `CHEN`
- **THEN** no SPI write frame is issued to the sensor

### Requirement: Serial independent of acquisition and display
Serial traffic within this protocol SHALL NOT reduce the acquisition rate or the display refresh rate, and SHALL NOT cause acquisition overruns.

#### Scenario: Host polling at 10 Hz
- **WHEN** a host sends `STAT?` and `MEAS? 100` alternately and continuously for 10 s
- **THEN** 10000 +/- 10 samples are acquired with no overrun, and the display refreshes at 10 Hz

### Requirement: Debug commands only in the debug build
Commands starting with `DBG:` SHALL be available only in the debug build; the release build SHALL answer them with `ERR unknown_command`.

#### Scenario: Release build
- **WHEN** the host sends `DBG:STATS` to a release build
- **THEN** the controller answers `ERR unknown_command`

### Requirement: Debug reports and diagnostics
The debug build SHALL provide `DBG:INFO` (firmware version, reset reason, sensor state, chip ID, calibration, ASIC STATUS bits), `DBG:STATS` (timing statistics, counters), `DBG:RAW` (raw burst and EEPROM frames), `DBG:BUTTONS` (button pin levels for 3 s), `DBG:EEPROM` (formatted dump of all 256 EEPROM bytes with sum and key) and `DBG:FAULT FRAMES ON|OFF` and `DBG:FAULT HANG` (fault injection).

#### Scenario: Watchdog test
- **WHEN** the host sends `DBG:FAULT HANG`
- **THEN** the controller answers `OK`, acquisition stops and the controller resets within 1 s

### Requirement: Debug check results
`DBG:CHECK <id> [TIGHT]` SHALL run one verification check (B3, B6, A1, A4, A5, A7; A1 also reports A3) and send one data line per check, `CHECK <id> PASS|FAIL key=value ...`, judged against the documented thresholds, followed by `OK`. With `TIGHT`, deliberately tightened thresholds SHALL be used so that the check fails on a correct device.

#### Scenario: Burst budget
- **WHEN** the host sends `DBG:CHECK B3` and the longest operational burst read took 74 us
- **THEN** the response contains `CHECK B3 PASS` with the measured maximum and the 200 us limit

#### Scenario: Tightened check
- **WHEN** the host sends `DBG:CHECK A7 TIGHT` on a correctly working device
- **THEN** the response contains `CHECK A7 FAIL`

### Requirement: Debug check suite
`DBG:SUITE [TIGHT]` SHALL send the `*IDN?` and `DBG:INFO` information, then run B6, B3, A4, A1/A3, A5 and A7 in this order, send the `DBG:STATS` report, and end with `OK pass=<n> fail=<n>`. It SHALL answer `ERR not_operational` without running any check if the sensor is not operational.

#### Scenario: Healthy device
- **WHEN** the host sends `DBG:SUITE` to a correctly working device with an operational sensor
- **THEN** seven `CHECK ... PASS` lines are sent and the response ends with `OK pass=7 fail=0`

#### Scenario: Tightened suite
- **WHEN** the host sends `DBG:SUITE TIGHT` to a correctly working device
- **THEN** the response ends with `OK pass=<n> fail=<m>` where m is at least 1

#### Scenario: Abort the suite
- **WHEN** the host sends `ABORT` during the suite
- **THEN** the suite stops, fault injection is switched off, the panel page is restored, and the suite answers `ERR aborted`
