# Hardware verification

On-target checks for the controller firmware (change `senm3dx-controller-v1`). Host unit tests
(`pio test -e native`) cover the pure logic; this list covers what only the hardware can show.
Record the date, firmware version (INFO page or serial banner) and result for every item; an
item is done when it is marked **pass** or has a recorded follow-up.

Builds: `esp32` = release (`pio run -e esp32 -t upload`), `esp32_debug` = with serial fault
injection (`pio run -e esp32_debug -t upload`); serial console `pio device monitor`.

## Bring-up

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| B1 | Strapping pins | With sensor, level shifter and buttons connected: flash, then power-cycle 5 times. Boots every time; upload works without disconnecting anything. If not: record the failure, remap pins before continuing. | 1.7 | |
| B2 | Firmware version | Serial banner and INFO page show the `git describe` string of the build. | 1.6 | |
| B3 | Burst read | Bring-up sketch or INFO: plausible raw values (temperature ~23000-25000 counts at room temperature); one burst read < 30 us. | 4.2 | |
| B4 | Chip ID | INFO page shows the chip ID. Record whether it is non-zero on the actual sensor (Senis marks 0x1F8 "legacy"). | 4.3 | |
| B5 | Startup with sensor | Sensor connected: becomes operational, FIELD page shows values, gains match the sensor's own power-up gains, no write before the first panel/PLC command. | 4.3 | |
| B6 | Startup without sensor | Sensor connected but its supply off (or cable off before power-up): NO SENSOR, state "absent", no SPI write frames (logic analyser on MOSI: only 0x80/0x81 command bytes). | 4.3 | |

## Acquisition and timing

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| A1 | 1 kHz rate | 10 s of operation: SampleCounter advances 10000 +/- 10; INFO shows rate 1000 Hz and 0 overruns. | 7.1 | |
| A2 | Snapshot rate | Snapshot/sample count updates at 1 kHz (INFO rate) while the display refreshes. | 7.2 | |
| A3 | Display vs acquisition | Cycle through all pages incl. PLOT for 1 min: overrun counter stays 0, display refreshes at 10 Hz. | 8.2 | |
| A4 | Cycle time | Record max cycle time (INFO "max ...us") with EtherCAT in OP; record `MainTask()` share in design.md (EasyCAT risk). | 6.4 | |
| A5 | Command queue | Press buttons rapidly: drop counter (INFO "Drop") stays 0. `esp32_debug`, serial `q`: drop counter increases. | 7.3 | |
| A6 | Watchdog | `esp32_debug`, serial `h`: SampleCounter stops in TwinCAT, the controller resets within 1 s. | 7.4 | |
| A7 | Loss detection | `esp32_debug`, serial `f`: sensor reported lost after 10 samples, data invalid; `f` again: re-identified (chip ID, calibration) before data is valid. | 4.4 | |

## EtherCAT

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| E1 | EEPROM image | After loading `esi/SENM3DX.bin`: EEPROM read-back or TwinCAT online scan shows PDO sizes 33 in / 6 out. | 6.2 | |
| E2 | OP and inputs | TwinCAT with the imported ESI reaches OP; all input variables update. | 6.4 | |
| E3 | Gain change from the PLC | Documented handshake from a TwinCAT test program: CmdAck follows, CmdError 0, GainX/Y/Z in the inputs change. | 6.5 | |
| E4 | Gain change gap | PLC log during a gain change: a few samples with DataValid 0 and NaN fields, SampleCounter continues without a gap. | 9.3 | |
| E5 | Last writer wins | PLC sets GainZ = 2, then the panel cycles Z: inputs show 3. Then a PLC command: PLC value in effect. | 9.3 | |
| E6 | Cable removal | Remove the EtherCAT cable during operation: gain/channel unchanged, panel keeps working, ECAT state shows not OP. | 9.3 | |
| E7 | OFF via panel | Cycle an axis to OFF: PLC sees NaN for that field and the ChannelEnable bit cleared; temperature still valid. | 9.3 | |
| E8 | Overrange | Strong magnet near the sensor at G3000: Overrange flag in DeviceFlags and "!" on the FIELD page; DataValid stays 1. | 9.3 | |

## Front panel

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| P1 | Pages | FIELD, RAW, PLOT, INFO in this order; FIELD + axis X after power-up. Visual check of every page: decimals per gain, gain labels, overrange marker, dashes while invalid, "off", NO SENSOR screen, ECAT state, calibration status. | 8.3 | |
| P2 | PLC change visible | A PLC gain change appears on the display within 200 ms. | 8.2 | |
| P3 | Plot | A short magnet swipe shows as a spike; plot clears on axis or gain change; OFF axis shows "axis is off". | 8.4 | |
| P4 | INFO | Chip ID, calibration status and date (YYYY-MM-DD), ASIC EEPROM status, ECAT state, rate, firmware version, overruns, max cycle time, dropped commands, stack free bytes. | 8.5 | |
| P5 | Button rules | On INFO, axis and gain buttons do nothing; with no sensor, axis and gain buttons do nothing on every page. | 8.6 | |
| P6 | Power-up adopts sensor gain | Set gains, power-cycle only the controller (sensor stays powered): the sensor's current gains are shown and nothing is written. Power-cycle both: the sensor's EEPROM defaults are shown. | 9.3 | |

## Calibration block end-to-end

| # | Check | Procedure | Task | Result |
|---|---|---|---|---|
| C1 | Block on a real sensor | Raspberry Pi + Senis library: back up the full EEPROM, write `test/vectors/calblock/valid.bin` at 0x180, update the ASIC checksum (see `docs/calibration-block.md`), power-cycle the sensor. Controller shows Cal valid 2026-11-12; spot check field against the expected mT; STATUS bits 0/1 clear (INFO "ASIC EEPROM ok"). Restore the backup afterwards if desired. | 9.2 | |
