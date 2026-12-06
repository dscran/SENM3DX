# Serial protocol

Line-based request/response protocol on the controller's USB serial port, for scripts (a
calibration rig, a Tango device server) and for people at a terminal. The normative
definition is the `serial-interface` spec (`openspec/specs/serial-interface/spec.md`, until
archived `openspec/changes/serial-interface/specs/serial-interface/spec.md`).

## Port

- 115200 baud, 8N1, no flow control.
- **Leave DTR and RTS asserted when opening the port** (pyserial's default). On this board
  the USB-serial adapter's DTR/RTS lines drive EN and GPIO0 through the usual auto-reset
  circuit: both asserted or both deasserted is harmless, RTS asserted alone resets the
  ESP32. Linux asserts both when the port opens; setting `dtr`/`rts` to `False` before
  `open()` then resets the board, because pyserial clears DTR before RTS. pyserial:

  ```python
  import serial
  port = serial.Serial("/dev/ttyUSB0", 115200, timeout=2)  # DTR/RTS untouched: no reset
  ```

- `tools/serial_capture.py` is a minimal client: it opens the port this way, sends
  requests in a loop and reports every response line that is not plain ASCII in hex
  (`--log` keeps all received lines).
- **Resync** after opening the port or after an error on the host side: send an empty line,
  discard everything received until the line has been quiet for ~100 ms, then send `*IDN?`
  and wait for its `OK` line. Output from before the firmware starts (boot ROM, libraries
  during startup) has no `#` prefix and is not part of the protocol. The first open after
  flashing can deliver a burst of stale bytes (the adapter still at the upload baud rate
  when the new firmware booted); waiting for a quiet line discards it.
- **Check every response.** The USB link has been seen to replace a chunk of a response
  with `0xFF` bytes (`docs/verification.md`, note 2). A response with a byte outside
  printable ASCII (CR before LF allowed), or one that does not end with an `OK`/`ERR` line
  within the expected time, is failed: resync and repeat the request. All queries are
  safe to repeat; `GAIN`/`CHEN` set an absolute state and are safe as well.

## Framing

- Requests are ASCII lines terminated by LF; a CR is ignored (CRLF works).
- At most 255 characters per line; a longer line is discarded and answered with
  `ERR line_too_long`. The next line is handled normally.
- Keywords and keyword arguments (`X`, `TIGHT`, `ON`) are case-insensitive. Arguments are
  separated by spaces.
- Numbers: decimal (`256`) or hexadecimal with `0x` (`0x100`). No sign.
- An empty line is ignored (no response).

## Responses

Every request is answered by zero or more **data lines** followed by exactly one
**terminal line**:

- `OK` or `OK key=value ...` - the request succeeded.
- `ERR <code>` or `ERR <code> key=value ...` - it failed; see the error codes below.

Payload values are `key=value` pairs separated by single spaces; values never contain
spaces. Data lines never start with `OK`, `ERR` or `#`. Numbers that cannot be computed
(no valid sample, disabled axis) are written as `nan`.

**One request at a time.** A request sent while another is running is answered with
`ERR busy` and otherwise ignored - except `ABORT`. A host therefore waits for the terminal
line before it sends the next request.

## Unsolicited lines

Every line that is not part of a response starts with `#`: the startup banner, sensor link
changes, command completions, EtherCAT state changes, and in the debug build button presses.

```
# SENM3Dx controller 0bb947a, reset reason: power-on
# [66] sensor ok (last failure: -)
# [158] event 4: 8 0 0 desc="EtherCAT status: ESM state (1 init, 2 preop, 4 safeop, 8 op), +128 SM watchdog"
```

`#` lines are complete lines and may appear between the lines of a response, never inside
one. They are written only while enough transmit buffer is free; otherwise they are dropped
and counted (`dropped_log=` in `STAT?`), so a host that does not read cannot block the
controller. Hosts should ignore `#` lines they do not need.

## Commands

Examples show the request after `>` and the response; values are illustrative.

### `*IDN?` - identification

```
> *IDN?
OK model=SENM3DX fw=0bb947a chip=000000000000
```

`fw` is `git describe --always --dirty` of the build; `chip` the 6 chip ID bytes (EEPROM
0x1F8-0x1FD) as 12 hex digits, zeros when not programmed.

### `HELP?` - command list

```
> HELP?
*IDN?                 model, firmware version, chip ID
...
ABORT                 end the running request
OK
```

The debug build appends its `DBG:` commands.

### `STAT?` - status

```
> STAT?
OK link=ok gain=0,0,2 chen=7 cal=absent asic_eeprom=invalid status=0x1D ecat=op flags=0x13 samples=123456 overruns=0 overruns_startup=2 dropped_cmd=0 dropped_log=0
```

| Key | Meaning |
|---|---|
| `link` | sensor link: `ok` (operational), `identifying`, `absent`, `lost` |
| `gain` | gain code per axis X,Y,Z: 0 G3000 (+/-20 mT), 1 G1500, 2 G150, 3 G15 (+/-4000 mT) |
| `chen` | channel enable mask, bit0 X, bit1 Y, bit2 Z |
| `cal`, `cal_date` | calibration block `valid` (with date), `absent` or `corrupt` |
| `asic_eeprom` | ASIC EEPROM checksum/key at identification: `ok` or `invalid` |
| `status` | sensor STATUS register of the latest sample |
| `ecat` | EtherCAT state: `absent` (no board), `init`, `preop`, `boot`, `safeop`, `op` |
| `flags` | DeviceFlags of the EtherCAT input image (see `docs/twincat-integration.md`) |
| `samples` | acquisition cycles since boot |
| `overruns` | acquisition cycle overruns while the sensor is operational (must stay 0) |
| `overruns_startup` | overruns in other states (probe, identification); the first cycle after power-up usually overruns |
| `dropped_cmd`, `dropped_log` | dropped panel commands, dropped `#` lines |

### `MEAS? <n>` - averaged measurement

Takes the next `n` samples (1-10000, 1 ms each) and answers with mean and standard
deviation of the valid ones.

```
> MEAS? 1000
OK n=1000 valid=1000 gain=0,0,0 chen=7 cal=absent x_mt=1.00012 x_mt_std=0.00103 x_raw=33768.12 x_raw_std=1.03 y_mt=... z_mt=... t_c=23.012 t_c_std=0.012 t_raw=23777.10 t_raw_std=2.01 ox=0 oy=0 oz=0
```

- `n` samples taken, `valid` of them in the statistics (samples during a gain switch or
  implausible bursts are not valid). Whether `valid < n` is acceptable is up to the host.
- Per axis `x`, `y`, `z`: `_mt` mean field in mT, `_mt_std` its standard deviation, `_raw`
  and `_raw_std` the same in ADC counts. Temperature `t`: `_c` in degC.
- Standard deviations are population standard deviations (divided by `valid`).
- The mT mean is the conversion of the raw mean with the coefficients in use (calibration
  block or nominal, `cal=`), at the gains reported in `gain=`.
- A disabled axis reports its raw values (0) and `nan` for mT. With `valid=0` all means and
  standard deviations are `nan`.
- `ox`, `oy`, `oz`: valid samples at a saturation threshold; they are included in the means.

Errors, without partial results:

| Response | When |
|---|---|
| `ERR not_operational` | sensor not operational at the start |
| `ERR state_changed` | gain or channel enable changed during the measurement (panel, PLC, serial) |
| `ERR sensor_lost n=<samples so far>` | sensor lost during the measurement; a `#` line reports the loss |
| `ERR aborted` | `ABORT` |

### `GAIN <axis> <code>` - set gain

```
> GAIN Y 3
OK gain=0,3,0 chen=7
```

Axis `X`, `Y` or `Z`, gain code 0-3. Applied in arrival order together with panel and PLC
commands (last writer wins); the response follows when the gain switch is complete (a few
ms) and reports the gain and channel state read back from the sensor.

### `CHEN <mask>` - channel enable

```
> CHEN 5
OK gain=0,3,0 chen=5
```

Mask 0-7, bit0 X, bit1 Y, bit2 Z. The temperature channel always stays enabled.

Errors of `GAIN` and `CHEN`:

| Response | When |
|---|---|
| `ERR invalid_argument` | axis, gain code or mask out of range; nothing changed |
| `ERR not_operational` | sensor not operational; nothing changed |
| `ERR command_failed gain=... chen=...` | busy timeout or read-back mismatch; the read-back state |
| `ERR queue_full` | command queue full (panel flooding); retry |

### `EEPROM? <addr> <len>` - read sensor EEPROM

```
> EEPROM? 0x1F8 8
OK addr=0x1F8 len=8 data=000000000000A522 sum=C7
```

Address in datasheet numbering (0x100-0x1FF), the range must stay inside the EEPROM. One
byte is read per millisecond, so `len` bytes take about `len` ms. `sum` is the sum of the
bytes modulo 256 as two hex digits; over all 256 bytes it must be `00` for the ASIC to
accept its EEPROM. Read-only; needs an operational sensor (`ERR not_operational`);
`ERR command_failed reason=no_ack|busy_timeout` if the sensor does not answer.

### `CAL?` - calibration block

```
> CAL?
OK status=valid date=2026-11-12 block=4D33013C...
```

`block` is the 60 bytes at 0x180 as stored in the EEPROM now (120 hex digits, layout in
`docs/calibration-block.md`); `status` (and `date` when valid) is what the controller found
at identification.

### `ABORT`

Ends the running request: it answers `ERR aborted`, then `ABORT` answers `OK`. A gain or
channel change already started is still completed by the controller. With nothing running,
`ABORT` answers `OK`.

```
> MEAS? 10000
> ABORT
ERR aborted
OK
```

## Error codes

| Code | Meaning |
|---|---|
| `unknown_command` | keyword not known (also `DBG:` commands in the release build) |
| `invalid_argument` | missing, extra or out-of-range argument |
| `line_too_long` | request longer than 255 characters |
| `busy` | another request is running |
| `aborted` | the request was ended by `ABORT` |
| `not_operational` | the request needs an operational sensor |
| `sensor_lost` | the sensor was lost while the request ran |
| `state_changed` | gain or channel enable changed during `MEAS?` |
| `command_failed` | gain/channel change or EEPROM read failed on the sensor |
| `queue_full` | internal queue full; retry |

## Debug build (`esp32_debug`)

Only the debug build accepts these; the release build answers `ERR unknown_command`.

| Command | Response |
|---|---|
| `DBG:INFO` | data lines: firmware, reset reason, sensor state, chip ID; calibration; ASIC STATUS bits; EtherCAT state, PDO sizes, core of the serial port |
| `DBG:STATS` | data lines: burst / EEPROM / `MainTask()` / cycle timing per phase (n, min/mean/max us), max cycle, overruns, SPI write frames, invalid samples per gain change, boot to OP, dropped commands/records/log lines, render count, stack |
| `DBG:CHECK <id> [TIGHT]` | one `CHECK <id> PASS\|FAIL key=value ...` data line (A1 also gives A3), then `OK` |
| `DBG:SUITE [TIGHT]` | identification and INFO lines, checks B6, B3, A4, A1/A3, A5, A7, STATS lines, `OK pass=<n> fail=<n>` |
| `DBG:RAW` | data lines with one raw burst frame and one 64-byte EEPROM read frame |
| `DBG:BUTTONS` | 3 s of button pin levels, one line per 100 ms (`level/changes`) |
| `DBG:EEPROM` | all 256 EEPROM bytes as 16 data lines, then sum, key and the checksum byte for sum 0 |
| `DBG:FAULT FRAMES ON\|OFF` | implausible sensor frames on/off (`OK frames=1`) |
| `DBG:FAULT HANG` | `OK`, then the acquisition task hangs and the watchdog resets the controller |

Check ids, thresholds and procedures: `docs/verification.md`. `DBG:CHECK A7` and the suite
inject implausible frames for about 0.6 s, which the PLC sees as DataValid 0. `ABORT`
during a check or the suite switches fault injection off and restores the panel page.

```
> DBG:CHECK B3
CHECK B3 PASS burst_max_us=74 limit_us=200 n=123456
OK
> DBG:SUITE
model=SENM3DX fw=0bb947a chip=000000000000
...
CHECK B6 PASS write_frames=3 command_writes=3 sensor=ok
CHECK B3 PASS burst_max_us=74 limit_us=200 n=123456
CHECK A4 PASS cycle_max_us=520 limit_us=800 n=123456 maintask_max_us=434
CHECK A1 PASS samples=10000 expected=10000 tolerance=10 window_us=10000368 overruns=0
CHECK A3 PASS renders=100 render_hz=9.9 max_render_us=29926 overruns=0
CHECK A5 PASS dropped_before=0 dropped_after=12
CHECK A7 PASS lost_after=10 expected=10 reprobe_after=501 identify_cycles=66 valid_after=0 cal=absent
...
OK pass=7 fail=0
```
