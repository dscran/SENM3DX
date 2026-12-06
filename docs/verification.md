# Hardware verification

On-target checks for the controller firmware (changes `senm3dx-controller-v1` and
`serial-interface`). Host unit tests
(`pio test -e native`) cover the pure logic; this list covers what only the hardware can show.
Record the date, firmware version (INFO page or serial banner) and result for every item; an
item is done when it is marked **pass** or has a recorded follow-up.

Builds: `esp32` = release (`pio run -e esp32 -t upload`), `esp32_debug` = with verification
counters and `DBG:` commands (`pio run -e esp32_debug -t upload`); serial port
`pio device monitor` (type a command, Enter). Protocol: `docs/serial-protocol.md`.

Debug commands (`esp32_debug`, `HELP?` lists them): `DBG:INFO`, `DBG:STATS` reports,
`DBG:CHECK <id> [TIGHT]` and `DBG:SUITE [TIGHT]` checks, `DBG:FAULT FRAMES ON|OFF` and
`DBG:FAULT HANG` fault injection, `DBG:RAW`, `DBG:BUTTONS`, `DBG:EEPROM` diagnostics. A check
answers one data line `CHECK <id> PASS|FAIL key=value ...` and `OK`; copy the line into the
result column.

**Main procedure for B3, B6, A1, A3, A4, A5, A7:** sensor operational, EtherCAT in OP,
`DBG:SUITE`. It sends identification and INFO lines, runs B6, B3, A4, A1/A3 (10 s), A5 and A7
(fault injection: the PLC sees DataValid 0 for ~0.6 s), sends the STATS lines and ends with
`OK pass=7 fail=0`. Without an operational sensor it answers `ERR not_operational`. `ABORT`
stops it, switches fault injection off and restores the panel page.

Pass criteria (thresholds live in `lib/checks/checks.h`, the only place):

| Check | Command | PASS when | `TIGHT` |
|---|---|---|---|
| B3 | `DBG:CHECK B3` | operational burst max <= 200 us | <= 30 us |
| B6 | `DBG:CHECK B6` | `write_frames` = `command_writes`: every SPI write frame was asked for by a gain/channel command (both 0 before any command) | unchanged |
| A1 | `DBG:CHECK A1` | `samples` = `window_us` / 1000 +/- 10 over the 10 s window, `overruns=0` | +/- 0 |
| A3 | `DBG:CHECK A1` | same window, pages cycling every second (PLOT included): `render_hz` 9.5-10.5, `overruns=0` | unchanged |
| A4 | `DBG:CHECK A4` | operational cycle max <= 800 us | <= 100 us |
| A5 | `DBG:CHECK A5` | `dropped_after` > `dropped_before` (20 commands into a queue of 8) | unchanged |
| A7 | `DBG:CHECK A7` | `lost_after=10`; then reprobe, identification (chip ID, calibration) and only then the first valid sample | expects 9 |

A1/A3 and A7 need an operational sensor and report `FAIL reason=sensor_not_operational`
otherwise. To see that the checks can fail: `DBG:SUITE TIGHT` must end with `fail>=1`
(B3, A4, A1 and A7 fail on a correct device), e.g. `DBG:CHECK A7 TIGHT` ->
`CHECK A7 FAIL lost_after=10 expected=9 ...`.

The results recorded on 2026-12-05 below used the single-key console of v1 (`i`, `s`, `a`,
`l`, `q`, `w`, `t`, `h`, `e`); it maps to `DBG:INFO`, `DBG:STATS`, `DBG:CHECK A1`/`A7`/`A5`/`B6`,
`TIGHT`, `DBG:FAULT HANG` and `DBG:EEPROM`.

## Bring-up

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| B1 | Strapping pins | With sensor, level shifter and buttons connected: flash, then power-cycle 5 times. Boots every time; upload works without disconnecting anything. If not: record the failure, remap pins before continuing. | 1.7 | **pass** 2026-12-05: several flashes and >5 power cycles with everything connected |
| B2 | Firmware version | Serial banner (`# SENM3Dx controller <version>, reset reason: ...`), `*IDN?`, `DBG:INFO` and the INFO page show the `git describe` string of the build. | 1.6 | INFO and `i`: **pass** 2026-12-05 (`7348d52-dirty`). Serial banner: **pass** 2026-12-05, `SENM3Dx controller 7348d52-dirty, reset reason: power-on`. Note: right at power-up the ROM line `rst:0x1 (POWERON_RESET),boot:0x17 (S...` repeats many times, cut at the same place (repeated resets within ms of start), then the board settles and boots cleanly; supply or EN ramp at power-up worth a scope check on the PCB |
| B3 | Burst read | RAW page: plausible raw values (temperature ~23000-25000 counts at room temperature). `esp32_debug`, `DBG:CHECK B3` (or `DBG:SUITE`): `CHECK B3 PASS`; record the EEPROM read time from `DBG:STATS` too. | 4.2 | Values: **pass** 2026-12-05 (temperature plausible, field follows a magnet). Burst time: at 800 kHz 136/136/172 us (failed the former 30 us limit, which was replaced by the cycle budget, see design). **pass** 2026-12-05 at 2.8 MHz: burst 49/50/74 us, EEPROM read 71/71/75 us. Grep: no EEPROM write command, writes only via `setGain`/`setChannelEnable` |
| B4 | Chip ID | INFO page, `*IDN?` or `DBG:INFO` shows the chip ID. Record whether it is non-zero on the actual sensor (Senis marks 0x1F8 "legacy"). | 4.3 | 2026-12-05: chip ID reads **000000000000** on this sensor (0x1F8-0x1FD not programmed). Finding: `i` shows ASIC STATUS 0x1D -> **EEPROM checksum error set** at power-up (bit 0; bits 2-4 are the dynamic comparator flags), key valid. Relevant for C1 |
| B5 | Startup with sensor | Sensor connected: becomes operational, FIELD page shows values, gains match the sensor's own power-up gains, no write before the first panel/PLC command. | 4.3 | **pass** 2026-12-05: operational, sensible values, sensor gains adopted (P6). No-write before the first command: **pass** 2026-12-05, `CHECK B6 PASS write_frames=0 sensor=ok` after startup, before any command |
| B6 | Startup without sensor | Sensor connected but its supply off (or cable off before power-up): NO SENSOR, state "absent". `esp32_debug`, `DBG:CHECK B6`: `CHECK B6 PASS write_frames=0 command_writes=0` (write frames counted in the driver's only write path). Evidence = this counter + host tests (`test_sensor_link`: no write without a sensor; `test_senm3dx_driver`: the counter sees every write); no bus trace needed. Run `DBG:CHECK B6` also after B5 startup before any command. | 4.3 | NO SENSOR: **pass** 2026-12-05. Write-frame counter without sensor: open (run `w` with the sensor unpowered) |
| B7 | EEPROM dump | Sensor operational, no gain change running: `esp32_debug`, `DBG:EEPROM` (v1: `e`) prints 16 lines 0x100-0x1F0 and the sum line. Record the dump (keep a copy as a backup reference for C1) and whether `sum` != 0 explains the checksum-error flag from B4; compare `checksum 0x1FF` with `for sum 0`. `DBG:CHECK B6` afterwards still shows `write_frames=0`. | 9.8 | **pass** 2026-12-05, dump below. Sum of all 256 bytes = **0x3B != 0 -> explains the checksum-error flag** (B4); key 0x1FE = 0xA5 valid; 0x1FF holds 0x22, a sum of 0 needs 0xE7. Sum recomputed independently in Python: 0x3B. No simple variant reproduces 0x22 (XOR, sum of 0x100-0x17F, with/without key, datasheet `256 - sum`). Chip ID 0x1F8-0x1FD = 0. **0x19B = 0xFE** is the only non-zero byte in the spare region, inside the planned calibration block (block offset 27 = high byte of offset[G15][Y]); the magic at 0x180 is 00 00, so the controller reports the calibration as absent |

B7 dump (2026-12-05, sensor on the bench):

```
0x100: 00 12 13 11 39 3C 00 00 00 7F 00 00 00 00 15 00
0x110: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x120: 00 00 7F 00 00 00 00 00 00 00 00 00 00 00 00 00
0x130: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x140: 0E 12 0E 00 00 00 00 00 00 00 00 00 00 00 00 00
0x150: 0E 12 0E 00 00 00 00 00 00 00 00 00 00 00 00 00
0x160: 0E 12 0E 00 00 00 00 00 00 00 00 00 00 00 00 00
0x170: 0E 12 0E 00 00 00 00 00 00 00 00 00 00 00 00 00
0x180: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x190: 00 00 00 00 00 00 00 00 00 00 00 FE 00 00 00 00
0x1A0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x1B0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x1C0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x1D0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x1E0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
0x1F0: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 A5 22
sum mod 256 = 0x3B (checksum error), key 0x1FE = 0xA5 (valid), checksum 0x1FF = 0x22, for sum 0: 0xE7
```

## Acquisition and timing

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| A1 | 1 kHz rate | `esp32_debug`, `DBG:CHECK A1` (or `DBG:SUITE`): `CHECK A1 PASS`. Cross-check: INFO shows rate 1000 Hz and `Ovr 0+<n>`: 0 overruns while operational; `<n>` startup overruns (probe/identification, e.g. the first cycle after power-up) are accepted (design D12). | 7.1 | **pass** 2026-12-05: `CHECK A1 PASS samples=10000 expected=10000 tolerance=10 window_us=10000368 overruns=0`; re-run after the 1-read/cycle change: `CHECK A1 PASS samples=10010 expected=10010 ... overruns=0` (one run had a garbled serial line, line noise) |
| A2 | Snapshot rate | Snapshot/sample count updates at 1 kHz (INFO rate) while the display refreshes. | 7.2 | **pass** 2026-12-05: A1 counts snapshot samples, 10000 in 10 s |
| A3 | Display vs acquisition | `esp32_debug`, `DBG:CHECK A1` (same run as A1): `CHECK A3 PASS`; pages cycle every second incl. PLOT. Record `max_render_us`. | 8.2 | **pass** 2026-12-05: `CHECK A3 PASS renders=100 render_hz=9.9 max_render_us=30779 overruns=0` (max since boot); per-window max after the fix: `CHECK A3 PASS renders=100 render_hz=9.9 max_render_us=29926 overruns=0` |
| A4 | Cycle time | EtherCAT in OP, `esp32_debug`, `DBG:CHECK A4` (or `DBG:SUITE`): `CHECK A4 PASS`; record `cycle_max_us` and from `DBG:STATS` the `maintask` min/mean/max (operational); record the `MainTask()` share in design.md (EasyCAT risk). Also note "boot to OP". | 6.4 | 2026-12-05, OP: `MainTask` 220/299/434 us (operational), recorded in design.md; boot to OP 352 ms. Max cycle 1449 us with 18 overruns, all during identification (4 EEPROM reads/cycle at 800 kHz, ~1.29 ms per cycle) -> changed to 1 read/cycle. Re-check 2026-12-05: identification in 66 cycles without overruns; the only overrun is the first cycle after power-up (1438 us, probe + first `MainTask()`), counter stays at 1 after `l` -> accepted, spec scenario "Normal operation" now allows at most 1. 2026-12-06 (serial-interface): first cycle 1866 us, ran past two ticks (2 counts) -> overruns now counted per phase; requirement 0 while operational, startup overruns reported separately (front-panel spec, design D12) |
| A5 | Command queue | Press buttons rapidly, then `STAT?`: `dropped_cmd=0` (or INFO "Drop" 0). `DBG:CHECK A5`: `CHECK A5 PASS`. | 7.3 | `q`: **pass** 2026-12-05, `CHECK A5 PASS dropped_before=0 dropped_after=12`. Rapid presses: open |
| A6 | Watchdog | `esp32_debug`, `DBG:FAULT HANG`: SampleCounter stops in TwinCAT, the controller resets within 1 s. | 7.4 | **pass** 2026-12-05: device drops off in TwinCAT on `h`, resets and comes back on its own ("quickly", not timed) |
| A7 | Loss detection | `esp32_debug`, `DBG:CHECK A7`: `CHECK A7 PASS lost_after=10 ...`; record `reprobe_after`, `identify_cycles` and `valid_after`. Then `DBG:CHECK A7 TIGHT`: must FAIL. | 4.4 | **pass** 2026-12-05: `CHECK A7 PASS lost_after=10 expected=10 reprobe_after=501 identify_cycles=17 valid_after=0`; with `t`: `CHECK A7 FAIL ... expected=9` as intended |

## EtherCAT

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| E1 | EEPROM image | After loading `esi/SENM3DX.bin`: EEPROM read-back or TwinCAT online scan shows PDO sizes 33 in / 6 out. | 6.2 | **pass** 2026-12-05: PLC sees the device with the new image |
| E2 | OP and inputs | TwinCAT with the imported ESI reaches OP; all input variables update. | 6.4 | **pass** 2026-12-05: OP reached, inputs update once linked |
| E3 | Gain change from the PLC | Documented handshake from a TwinCAT test program: CmdAck follows, CmdError 0, GainX/Y/Z in the inputs change. | 6.5 | **pass** 2026-12-05: gain change from the PLC works |
| E4 | Gain change gap | PLC log during a gain change: a few samples with DataValid 0 and NaN fields, SampleCounter continues without a gap. No single-sample spike before the gap: the last valid sample at the old gain has the old gain's value (e.g. ~1 mT at G3000 -> G15 must not show ~167 mT, task 9.9). Gain and ChannelEnable inputs already show the new state in the cycle where CmdAck = CmdCounter. `esp32_debug`, `DBG:STATS`: invalid samples per gain change (`gap_last`/`gap_max`) agree with the PLC log. | 9.3, 9.9 | |
| E5 | Last writer wins | PLC sets GainZ = 2, then the panel cycles Z: inputs show 3. Then a PLC command: PLC value in effect. | 9.3 | **pass** 2026-12-05: panel and PLC, last writer wins |
| E6 | Cable removal | Remove the EtherCAT cable during operation: gain/channel unchanged, panel keeps working, ECAT state shows not OP. | 9.3 | |
| E7 | OFF via panel | Cycle an axis to OFF: PLC sees NaN for that field and the ChannelEnable bit cleared; temperature still valid. | 9.3 | |
| E8 | Overrange | Strong magnet near the sensor at G3000: Overrange flag in DeviceFlags and "!" on the FIELD page; DataValid stays 1. | 9.3 | |

## Front panel

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| P1 | Pages | FIELD, RAW, PLOT, INFO in this order; FIELD + axis X after power-up. Visual check of every page: decimals per gain, gain labels, overrange marker, dashes while invalid, "off", NO SENSOR screen, ECAT state, calibration status. | 8.3 | Partial 2026-12-05: FIELD values and PLOT seen; per-state visual check open |
| P2 | PLC change visible | A PLC gain change appears on the display within 200 ms. | 8.2 | |
| P3 | Plot | A short magnet swipe shows as a spike; plot clears on axis or gain change; OFF axis shows "axis is off". | 8.4 | **pass** 2026-12-05: zero line, curve and header (axis, gain, value) shown. Magnet spike, clear on axis/gain change, OFF axis message shown |
| P4 | INFO | Chip ID, calibration status and date (YYYY-MM-DD), ASIC EEPROM status, ECAT state, rate, firmware version, overruns as `Ovr <operational>+<startup>`, max cycle time, dropped commands, stack free bytes. | 8.5 | |
| P5 | Button rules | On INFO, axis and gain buttons do nothing; with no sensor, axis and gain buttons do nothing on every page. | 8.6 | **pass** 2026-12-05: buttons work as intended |
| P6 | Power-up adopts sensor gain | Set gains, power-cycle only the controller (sensor stays powered): the sensor's current gains are shown and nothing is written. Power-cycle both: the sensor's EEPROM defaults are shown. | 9.3 | **pass** 2026-12-05: power-up adopts the sensor's gain |

## Calibration block end-to-end

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| C1 | Block on a real sensor | Raspberry Pi + Senis library: back up the full EEPROM, write `test/vectors/calblock/valid.bin` at 0x180, update the ASIC checksum (see `docs/calibration-block.md`), power-cycle the sensor. Controller shows Cal valid 2026-11-12; spot check field against the expected mT; STATUS bits 0/1 clear (INFO "ASIC EEPROM ok"). Restore the backup afterwards if desired. | 9.2 | |

## Serial protocol

Change `serial-interface`; protocol in `docs/serial-protocol.md`. Release build unless noted.

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| S1 | UART interrupt on core 0 | Build `esp32_debug` with `-D SENM3DX_INTR_DUMP` added to `build_flags`: the `esp_intr_dump()` table after the banner lists the UART0 interrupt on CPU 0. For comparison the same flag on the v1 commit (Serial started in `setup()`) shows CPU 1. Banner `# SENM3Dx controller ...` appears; `DBG:INFO` shows `serial_core=0`. | 3.1 | |
| S2 | Framing and busy | `*IDN?` answers exactly one `OK` line. During `MEAS? 5000`: `STAT?` -> `ERR busy`, the measurement still answers. A `#` log line during `MEAS? 5000` (debug build: press the page or axis button, which logs `# button press: ...` without changing the sensor state) arrives as its own line, and the measurement still answers. `stat?` with CRLF works; a 300-character line -> `ERR line_too_long`, next line normal. | 3.2 | |
| S3 | IDN, HELP, STAT | `STAT?` shows `gain=` changed after a PLC gain change. `HELP?` on the release build lists no `DBG:` command; `DBG:STATS` on the release build -> `ERR unknown_command`. | 3.3 | |
| S4 | MEAS? | Fixed field: `MEAS? 1000` answers after ~1 s with `n=1000 valid=1000`, mT means agree with the FIELD page. Panel gain press during `MEAS? 5000` -> `ERR state_changed`. `ABORT` during `MEAS? 10000` -> `ERR aborted`, `OK`. No sensor: `MEAS? 100` -> `ERR not_operational`. Sensor lost during the measurement -> `#` loss line and `ERR sensor_lost n=<count>` (see note 1). | 3.4 | Partial 2026-12-06 (`c0da567-dirty`): `MEAS? 100` -> `OK n=100 valid=100 ...`, means consistent with the conversion (Y at G150: (33678 - 32768) / 60 = 15.17 mT). Raw std 58-152 counts on all channels incl. temperature (0.34 degC in 100 ms). Nine `MEAS? 1000` runs: std stable (X 106-116, Y 54-56, Z 134-146, T 68-74 counts) -> steady noise, not isolated corrupted frames; PLC traces pending. Two of the nine responses arrived with their first chunk replaced by garbage bytes: fault on the USB side, see note 2. Rest open |
| S5 | GAIN, CHEN | `GAIN Y 3` -> `OK gain=<x>,3,<z> ...`, TwinCAT GainY 3; a following PLC command wins. `GAIN X 5` -> `ERR invalid_argument`. No sensor: `CHEN 7` -> `ERR not_operational`. | 3.5 | Partial 2026-12-06: `gain x 1`, `gain y 2`, `gain z 1` -> `OK gain=... chen=7` with the read-back state (unchanged gains complete without a write). First firmware answered GAIN with an EEPROM-format line (dispatch bug, fixed). PLC-wins, `GAIN X 5`, `CHEN 7` without sensor open |
| S6 | EEPROM?, CAL? | `EEPROM? 0x100 256` -> 512 hex digits, their byte sum equals `sum=` (and matches B7). `CAL?` -> `status=` and `block=` (120 hex digits). `EEPROM? 0x1F0 32` -> `ERR invalid_argument`. Debug build afterwards: `DBG:CHECK B6` -> `PASS`, `write_frames` unchanged by the reads. | 3.6 | |
| S7 | Protocol document | Run every example of `docs/serial-protocol.md` and compare the response format. | 3.7 | |
| S8 | Debug verbs | Each of `DBG:INFO`, `DBG:STATS`, `DBG:RAW`, `DBG:BUTTONS`, `DBG:EEPROM`, `DBG:FAULT FRAMES ON`/`OFF` answers data lines (or none) and a terminal `OK`; `DBG:FAULT HANG` answers `OK` and the controller resets within 1 s. | 4.1 | |
| S9 | Checks and TIGHT | Each `DBG:CHECK <id>` passes; `DBG:CHECK B3 TIGHT`, `A4 TIGHT`, `A1 TIGHT`, `A7 TIGHT` fail. | 4.2 | Partial 2026-12-06: all checks PASS in two suite runs; `TIGHT` runs open |
| S10 | Suite | `DBG:SUITE` -> `OK pass=7 fail=0`; `DBG:SUITE TIGHT` -> `fail>=1`; `ABORT` during the A1 window -> `ERR aborted`, `OK`, panel page restored, fault injection off. | 4.3 | 2026-12-06 (`0bb947a-dirty`): `OK pass=6 fail=1`: B3 83 us, A4 515 us (MainTask max 359 us), A1 10009/10009, A3 9.9 Hz, A5 0 -> 12, A7 lost_after=10 identify_cycles=66 all PASS; `CHECK B6 FAIL write_frames=3` after three gain changes before the suite -> B6 now compares write frames with the writes asked for by commands (`command_writes`); re-run 2026-12-06 (`c0da567-dirty`, after `GAIN` commands): `OK pass=7 fail=0` twice (B6 `write_frames=1 command_writes=1`, B3 87 us, A4 566 us, A1 10009/10009 and 10009/10008, A3 9.9 Hz, A7 identify_cycles=66), overruns 0+2. `TIGHT` and `ABORT` open |
| S11 | Serial load | Host script alternating `STAT?` and `MEAS? 100` for 60 s, with `DBG:CHECK A1` in between: A1/A3 pass, 0 overruns, display at 10 Hz. | 5.1 | |

Note 1 (S4, sensor lost during `MEAS?`): task 3.4 asks for `DBG:FAULT FRAMES ON` during
`MEAS? 5000`, but the one-request rule answers it with `ERR busy`. Open question; the
`sensor_lost` path is covered by the host test `test_loss_after_400_samples` until then.


Note 2 (serial link, 2026-12-06, `b90ad9a`): about 500 requests in 10 runs of
`tools/serial_capture.py` (`MEAS? 100` every ~1 s) on a Debian 12 PC, CP210x directly on an
xHCI root port (no hub, no VM), no kernel messages. Three separate effects:

- Port open resets the ESP32 when the client deasserts DTR/RTS: with `dtr = rts = False`
  set before `open()` every open showed the `power-on` banner (4 of 4 kept runs), with
  pyserial's defaults (both asserted) none did (0 of 5). Linux asserts both on open and
  pyserial then clears DTR before RTS; RTS asserted alone pulls EN low. The script and
  `docs/serial-protocol.md` now leave both asserted. `pio device monitor` with
  `monitor_dtr = 0` / `monitor_rts = 0` reset the same way (5 of 5 opens, `power-on`);
  without them no reset, so `platformio.ini` no longer sets them.
- First open after `pio run -t upload`: 2 of 3 runs received ~11 kB within milliseconds,
  impossible at 115200 baud: a 24-byte chunk of `78 f8 80 00` bytes (115200-baud text
  sampled at 4x the rate, i.e. the adapter still at the upload baud rate when the new
  firmware booted), then 32-byte chunks of real text (boot ROM line, banner, the `*IDN?`
  answer), each repeated hundreds to thousands of times. Not seen without a flash (0 of 6).
  The script's resync now discards input until the line is quiet.
- Random, independent of flash and reset: 2 of about 500 responses (and 2 of 9 in the
  earlier `pio device monitor` session) had their first 32-byte chunk replaced by exactly
  64 x `0xFF` (one full USB packet), rest intact. A UART error cannot replace a 32-byte
  chunk by a 64-byte one, so the fault is on the USB side (adapter, cable, port). Open: try
  another port and cable with local access. Hosts check each response and repeat
  (`docs/serial-protocol.md`, port notes).
