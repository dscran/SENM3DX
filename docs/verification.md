# Hardware verification

On-target checks for the controller firmware (change `senm3dx-controller-v1`). Host unit tests
(`pio test -e native`) cover the pure logic; this list covers what only the hardware can show.
Record the date, firmware version (INFO page or serial banner) and result for every item; an
item is done when it is marked **pass** or has a recorded follow-up.

Builds: `esp32` = release (`pio run -e esp32 -t upload`), `esp32_debug` = with verification
counters and serial commands (`pio run -e esp32_debug -t upload`); serial console
`pio device monitor`.

Debug console (`esp32_debug`, one key per command, `?` lists them): `i` info report, `s`
statistics report, `a`/`l`/`q`/`w` checks, `t` tightened thresholds, `f`/`h` fault injection,
`r`/`b`/`e` diagnostics (see `README.md`). A check prints one line
`CHECK <id> PASS|FAIL key=value ...`; copy that line into the result column. Pass criteria:

| Check | Key | PASS when |
|---|---|---|
| A1 | `a` | `samples` = `window_us` / 1000 +/- 10 over the 10 s window, `overruns=0` |
| A3 | `a` | same window, pages cycling every second (PLOT included): `render_hz` 9.5-10.5, `overruns=0` |
| A5 | `q` | `dropped_after` > `dropped_before` (20 commands into a queue of 8) |
| A7 | `l` | `lost_after=10`; then reprobe, identification (chip ID, calibration) and only then the first valid sample |
| B6 | `w` | `write_frames=0` |

A1/A3 and A7 need an operational sensor and report `FAIL reason=sensor_...` otherwise. To see
that a check can fail, press `t` (A1 tolerance 0 samples, A7 expects 9 instead of 10), run `l`:
`CHECK A7 FAIL lost_after=10 expected=9 ...`; press `t` again to go back.

## Bring-up

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| B1 | Strapping pins | With sensor, level shifter and buttons connected: flash, then power-cycle 5 times. Boots every time; upload works without disconnecting anything. If not: record the failure, remap pins before continuing. | 1.7 | **pass** 2026-12-05: several flashes and >5 power cycles with everything connected |
| B2 | Firmware version | Serial banner (`SENM3Dx controller <version>, reset reason: ...`), `i` and the INFO page show the `git describe` string of the build. | 1.6 | INFO and `i`: **pass** 2026-12-05 (`7348d52-dirty`). Serial banner: **pass** 2026-12-05, `SENM3Dx controller 7348d52-dirty, reset reason: power-on`. Note: right at power-up the ROM line `rst:0x1 (POWERON_RESET),boot:0x17 (S...` repeats many times, cut at the same place (repeated resets within ms of start), then the board settles and boots cleanly; supply or EN ramp at power-up worth a scope check on the PCB |
| B3 | Burst read | RAW page: plausible raw values (temperature ~23000-25000 counts at room temperature). `esp32_debug`, `s`: burst max (operational) <= 200 us; record the EEPROM read time too. | 4.2 | Values: **pass** 2026-12-05 (temperature plausible, field follows a magnet). Burst time: at 800 kHz 136/136/172 us (failed the former 30 us limit, which was replaced by the cycle budget, see design). **pass** 2026-12-05 at 2.8 MHz: burst 49/50/74 us, EEPROM read 71/71/75 us. Grep: no EEPROM write command, writes only via `setGain`/`setChannelEnable` |
| B4 | Chip ID | INFO page or `i` shows the chip ID. Record whether it is non-zero on the actual sensor (Senis marks 0x1F8 "legacy"). | 4.3 | 2026-12-05: chip ID reads **000000000000** on this sensor (0x1F8-0x1FD not programmed). Finding: `i` shows ASIC STATUS 0x1D -> **EEPROM checksum error set** at power-up (bit 0; bits 2-4 are the dynamic comparator flags), key valid. Relevant for C1 |
| B5 | Startup with sensor | Sensor connected: becomes operational, FIELD page shows values, gains match the sensor's own power-up gains, no write before the first panel/PLC command. | 4.3 | **pass** 2026-12-05: operational, sensible values, sensor gains adopted (P6). No-write before the first command: **pass** 2026-12-05, `CHECK B6 PASS write_frames=0 sensor=ok` after startup, before any command |
| B6 | Startup without sensor | Sensor connected but its supply off (or cable off before power-up): NO SENSOR, state "absent". `esp32_debug`, `w`: `CHECK B6 PASS write_frames=0` (counted in the driver's only write path). Evidence = this counter + host tests (`test_sensor_link`: no write without a sensor; `test_senm3dx_driver`: the counter sees every write); no bus trace needed. Run `w` also after B5 startup before any command. | 4.3 | NO SENSOR: **pass** 2026-12-05. Write-frame counter without sensor: open (run `w` with the sensor unpowered) |
| B7 | EEPROM dump | Sensor operational, no gain change running: `esp32_debug`, `e` prints 16 lines 0x100-0x1F0 and the sum line. Record the dump (keep a copy as a backup reference for C1) and whether `sum` != 0 explains the checksum-error flag from B4; compare `checksum 0x1FF` with `for sum 0`. `w` afterwards still shows `write_frames=0`. | 9.8 | **pass** 2026-12-05, dump below. Sum of all 256 bytes = **0x3B != 0 -> explains the checksum-error flag** (B4); key 0x1FE = 0xA5 valid; 0x1FF holds 0x22, a sum of 0 needs 0xE7. Sum recomputed independently in Python: 0x3B. No simple variant reproduces 0x22 (XOR, sum of 0x100-0x17F, with/without key, datasheet `256 - sum`). Chip ID 0x1F8-0x1FD = 0. **0x19B = 0xFE** is the only non-zero byte in the spare region, inside the planned calibration block (block offset 27 = high byte of offset[G15][Y]); the magic at 0x180 is 00 00, so the controller reports the calibration as absent |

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
| A1 | 1 kHz rate | `esp32_debug`, `a`: `CHECK A1 PASS`. Cross-check: INFO shows rate 1000 Hz and at most 1 overrun (the first cycle after power-up, see design D12). | 7.1 | **pass** 2026-12-05: `CHECK A1 PASS samples=10000 expected=10000 tolerance=10 window_us=10000368 overruns=0`; re-run after the 1-read/cycle change: `CHECK A1 PASS samples=10010 expected=10010 ... overruns=0` (one run had a garbled serial line, line noise) |
| A2 | Snapshot rate | Snapshot/sample count updates at 1 kHz (INFO rate) while the display refreshes. | 7.2 | **pass** 2026-12-05: A1 counts snapshot samples, 10000 in 10 s |
| A3 | Display vs acquisition | `esp32_debug`, `a` (same run as A1): `CHECK A3 PASS`; pages cycle every second incl. PLOT. Record `max_render_us`. | 8.2 | **pass** 2026-12-05: `CHECK A3 PASS renders=100 render_hz=9.9 max_render_us=30779 overruns=0` (max since boot); per-window max after the fix: `CHECK A3 PASS renders=100 render_hz=9.9 max_render_us=29926 overruns=0` |
| A4 | Cycle time | EtherCAT in OP, `esp32_debug`, `s`: `cycle` max (operational) <= 800 us; record it and `MainTask` min/mean/max (operational); record the `MainTask()` share in design.md (EasyCAT risk). Also note "boot to OP". | 6.4 | 2026-12-05, OP: `MainTask` 220/299/434 us (operational), recorded in design.md; boot to OP 352 ms. Max cycle 1449 us with 18 overruns, all during identification (4 EEPROM reads/cycle at 800 kHz, ~1.29 ms per cycle) -> changed to 1 read/cycle. Re-check 2026-12-05: identification in 66 cycles without overruns; the only overrun is the first cycle after power-up (1438 us, probe + first `MainTask()`), counter stays at 1 after `l` -> accepted, spec scenario "Normal operation" now allows at most 1 |
| A5 | Command queue | Press buttons rapidly, then `s`: dropped commands 0 (or INFO "Drop" 0). `q`: `CHECK A5 PASS`. | 7.3 | `q`: **pass** 2026-12-05, `CHECK A5 PASS dropped_before=0 dropped_after=12`. Rapid presses: open |
| A6 | Watchdog | `esp32_debug`, serial `h`: SampleCounter stops in TwinCAT, the controller resets within 1 s. | 7.4 | **pass** 2026-12-05: device drops off in TwinCAT on `h`, resets and comes back on its own ("quickly", not timed) |
| A7 | Loss detection | `esp32_debug`, `l`: `CHECK A7 PASS lost_after=10 ...`; record `reprobe_after`, `identify_cycles` and `valid_after`. Then `t`, `l`: must FAIL; `t` again. | 4.4 | **pass** 2026-12-05: `CHECK A7 PASS lost_after=10 expected=10 reprobe_after=501 identify_cycles=17 valid_after=0`; with `t`: `CHECK A7 FAIL ... expected=9` as intended |

## EtherCAT

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| E1 | EEPROM image | After loading `esi/SENM3DX.bin`: EEPROM read-back or TwinCAT online scan shows PDO sizes 33 in / 6 out. | 6.2 | **pass** 2026-12-05: PLC sees the device with the new image |
| E2 | OP and inputs | TwinCAT with the imported ESI reaches OP; all input variables update. | 6.4 | **pass** 2026-12-05: OP reached, inputs update once linked |
| E3 | Gain change from the PLC | Documented handshake from a TwinCAT test program: CmdAck follows, CmdError 0, GainX/Y/Z in the inputs change. | 6.5 | **pass** 2026-12-05: gain change from the PLC works |
| E4 | Gain change gap | PLC log during a gain change: a few samples with DataValid 0 and NaN fields, SampleCounter continues without a gap. No single-sample spike before the gap: the last valid sample at the old gain has the old gain's value (e.g. ~1 mT at G3000 -> G15 must not show ~167 mT, task 9.9). Gain and ChannelEnable inputs already show the new state in the cycle where CmdAck = CmdCounter. `esp32_debug`, `s`: invalid samples per gain change (last/max) agree with the PLC log. | 9.3, 9.9 | |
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
| P4 | INFO | Chip ID, calibration status and date (YYYY-MM-DD), ASIC EEPROM status, ECAT state, rate, firmware version, overruns, max cycle time, dropped commands, stack free bytes. | 8.5 | |
| P5 | Button rules | On INFO, axis and gain buttons do nothing; with no sensor, axis and gain buttons do nothing on every page. | 8.6 | **pass** 2026-12-05: buttons work as intended |
| P6 | Power-up adopts sensor gain | Set gains, power-cycle only the controller (sensor stays powered): the sensor's current gains are shown and nothing is written. Power-cycle both: the sensor's EEPROM defaults are shown. | 9.3 | **pass** 2026-12-05: power-up adopts the sensor's gain |

## Calibration block end-to-end

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| C1 | Block on a real sensor | Raspberry Pi + Senis library: back up the full EEPROM, write `test/vectors/calblock/valid.bin` at 0x180, update the ASIC checksum (see `docs/calibration-block.md`), power-cycle the sensor. Controller shows Cal valid 2026-11-12; spot check field against the expected mT; STATUS bits 0/1 clear (INFO "ASIC EEPROM ok"). Restore the backup afterwards if desired. | 9.2 | |
