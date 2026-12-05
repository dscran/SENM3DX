# Proposal

## Why

The controller's only machine interface is EtherCAT, which needs a PLC. A calibration rig (Tango/Sardana, Raspberry Pi or a lab PC) needs averaged raw readings at fixed fields, gain control and EEPROM reads over a plain USB connection. The debug console from `senm3dx-controller-v1` reacts to single keystrokes, which a script cannot drive reliably and which collides with any line-based protocol. This change adds one line-based serial protocol for both. It comes before the planned `calibration-via-controller` change, which adds the calibration block write path on top of it.

## What Changes

- New line-based, SCPI-like protocol on the USB serial port (115200 baud): one request, one response; a response is zero or more data lines followed by exactly one `OK ...` or `ERR <code> ...` line; unsolicited lines start with `#`; key=value payloads.
- Release-build commands: `*IDN?`, `HELP?`, `STAT?`, `MEAS? <n>` (n = 1-10000 samples: per-axis and temperature means and standard deviations in raw counts and in mT/degC, valid and overrange counts, gain/enable/calibration state), `GAIN <axis> <code>`, `CHEN <mask>` (through the command arbiter, same authority as panel and PLC), `EEPROM? <addr> <len>` (read-only), `CAL?` (calibration block bytes and status), `ABORT`.
- Debug-build commands as `DBG:` verbs. **BREAKING** for the debug build: the single-key console (`i`, `s`, `a`, `l`, `q`, `w`, `t`, `f`, `h`, `r`, `b`, `e`, `?`) is removed. The single-key commands are replaced by `DBG:INFO`, `DBG:STATS`, `DBG:CHECK <id> [TIGHT]`, `DBG:FAULT ...`, `DBG:RAW`, `DBG:BUTTONS` and `DBG:EEPROM`.
- `DBG:SUITE [TIGHT]`: runs all automatable checks in a fixed order (B6, B3, A4, A1/A3, A5, A7) and ends with `OK pass=<n> fail=<n>`. B3 (burst max <= 200 us) and A4 (operational cycle max <= 800 us) become judged checks.
- Serial is started on core 0, so UART interrupts are not serviced on the acquisition core; serial output never blocks the UI task.
- No sensor EEPROM writes; the calibration write path is the later `calibration-via-controller` change.

## Capabilities

### New Capabilities

- `serial-interface`: the USB serial request/response protocol: framing, release commands (identification, status, averaged measurement, gain/channel commands, EEPROM and calibration-block reads), abort, and the debug-build command set including the check suite.

### Modified Capabilities

None. The existing capability specs are still in the unarchived change `senm3dx-controller-v1`; their requirements stay as they are. The PLC/panel last-writer-wins rule is extended to serial commands by a requirement in `serial-interface`.

## Impact

- **Code**: `src/debug_console.*` replaced by a serial command module (line parser and response formatting as pure, host-tested code in `lib/`); `src/acquisition.cpp` gains a measurement accumulator and serial request handling (EEPROM reads, measurement) as state machines; `lib/arbiter` gains a serial command source; `src/main.cpp` / `src/ui_task.cpp` move `Serial.begin()` to the UI task.
- **Docs**: `README.md` command table, `docs/verification.md` procedures (keys -> `DBG:` verbs, suite), `platformio.ini` comment.
- **Dependencies**: builds on `senm3dx-controller-v1`, including its task 9.8 (EEPROM dump state machine); archive that change first.
- **External**: a host-side client (Python, Tango device server for Sardana) is out of scope here; the protocol is designed so that `MEAS? <n>` maps directly to a counter integration time.
