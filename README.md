# SENM3Dx controller

Firmware for an ESP32 controller that reads a Senis SENM3Dx 3D Hall sensor at 1 kHz and
publishes calibrated field values to a TwinCAT PLC over EtherCAT (EasyCAT), with a local OLED
display and three buttons.

## Hardware

| Part | Connection |
|---|---|
| ESP32-WROOM (esp32dev) | |
| SENM3Dx v2 sensor | HSPI: SCLK 14, MISO 12, MOSI 13, CS 15; SPI mode 1, 2.8 MHz (2.76 MHz actual), through a bidirectional level shifter |
| EasyCAT board (LAN9252) | VSPI: SCLK 18, MISO 19, MOSI 23, CS 5 |
| SSD1306 OLED 128x64 | I2C: SDA 21, SCL 22, address 0x3C, 400 kHz |
| Buttons, active low | axis GPIO 4, gain GPIO 17, page GPIO 2 |

GPIO 2, 12 and 15 are ESP32 strapping pins; boot and flashing must work with everything
connected (see the hardware checklist in `docs/verification.md`).

Front panel: the **page** button cycles FIELD, RAW, PLOT, INFO; the **axis** button selects
X, Y, Z; the **gain** button cycles the selected axis through G3000, G1500, G150, G15, OFF.

## Operating conditions

- **The sensor must only be connected or disconnected with the controller unpowered.**
  Hot-plugging is not supported: there is no sensor-presence signal and no switched sensor supply.
- The controller detects a lost sensor (10 consecutive implausible reads) and re-identifies a
  sensor that reappears, including its chip ID and calibration block. This only prevents stale
  identity or calibration from being applied; it does not make hot-plugging safe.

## Development environment

The toolchain is PlatformIO, installed in the conda env `senm3dx-dev`:

```sh
conda activate senm3dx-dev
pio --version
```

### Editor (clangd)

Stock clangd builds have no Xtensa backend and cannot parse ESP32 code. Use Espressif's clangd
(`clangd-esp-*` from <https://github.com/espressif/llvm-project/releases>, e.g. unpacked to
`~/.local/opt/esp-clangd`) and start it with

```sh
clangd --query-driver="$HOME/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32-elf-*"
```

so it can read the toolchain's system headers. Generate the compile database after changing
build flags or libraries:

```sh
pio run -e esp32 -t compiledb
```

`.clangd` only removes GCC-specific options; include paths come from `compile_commands.json`.

## Build, flash, test

```sh
conda activate senm3dx-dev
pio run -e esp32                    # build the firmware
pio run -e esp32 -t upload          # build and flash over USB
pio device monitor                  # serial port, 115200 baud
pio test -e native                  # host unit tests of the pure modules
```

The firmware version (`git describe --always --dirty`) is shown on the INFO page and in the
startup banner (`# SENM3Dx controller <version>, reset reason: <reason>`).

## Serial protocol

The USB serial port speaks a line-based request/response protocol (one request, one
response; `OK ...` or `ERR <code>` ends every response; unsolicited lines start with `#`).
Full description with examples: [`docs/serial-protocol.md`](docs/serial-protocol.md).
Hosts open the port with DTR/RTS left asserted (pyserial's default); deasserting them at
open resets the ESP32.

| Command | Action |
|---|---|
| `*IDN?` | model, firmware version, chip ID |
| `HELP?` | command list of the running build |
| `STAT?` | link state, gains, channels, calibration, EtherCAT state, counters |
| `MEAS? <n>` | mean and standard deviation of the next n samples (1-10000), raw and mT/degC |
| `GAIN <X\|Y\|Z> <code>` | gain code 0-3 (same authority as panel and PLC) |
| `CHEN <mask>` | channel enable, bit0 X, bit1 Y, bit2 Z |
| `EEPROM? <addr> <len>` | read sensor EEPROM (0x100-0x1FF), read-only |
| `CAL?` | calibration block bytes and status |
| `ABORT` | end the running request |

In `pio device monitor`, type a command and press Enter.

### Debug build

The debug build (`esp32_debug`) adds verification counters and `DBG:` commands; the release
build (`esp32`) contains none of them and answers `ERR unknown_command`. Every debounced
button press is logged as a `#` line.

```sh
pio run -e esp32_debug -t upload && pio device monitor
```

| Command | Action |
|---|---|
| `DBG:INFO` | firmware version, reset reason, sensor state, chip ID, calibration status and date, ASIC STATUS bits, EtherCAT |
| `DBG:STATS` | burst / EEPROM read / `MainTask()` / cycle times (n, min/mean/max in us, identifying and operational), max cycle time, overruns, SPI write frames, invalid samples per gain change, boot to EtherCAT OP, dropped commands and log lines, stack |
| `DBG:CHECK <id> [TIGHT]` | one verification check, `id` = B3, B6, A1 (also reports A3), A4, A5, A7; `TIGHT` uses deliberately wrong thresholds so the check fails |
| `DBG:SUITE [TIGHT]` | all automatable checks in order B6, B3, A4, A1/A3, A5, A7, ends with `OK pass=<n> fail=<n>` |
| `DBG:FAULT FRAMES ON\|OFF` | implausible sensor frames on/off |
| `DBG:FAULT HANG` | hang the acquisition task (watchdog reset) |
| `DBG:RAW` | one raw burst frame and one raw 64-byte EEPROM read frame in hex |
| `DBG:BUTTONS` | raw button pin levels for 3 s |
| `DBG:EEPROM` | all 256 sensor EEPROM bytes (read-only) as a hex table, with the byte sum mod 256 (0 = ASIC checksum ok), the key at 0x1FE and the checksum byte that would make the sum 0 |

Checks print one data line `CHECK <id> PASS|FAIL key=value ...`; the criteria are in
`docs/verification.md`.

Calibration block test vectors (`test/vectors/calblock/`) are regenerated with
`python3 test/vectors/calblock/generate.py`.

## Project layout

| Path | Contents |
|---|---|
| `src/` | startup, acquisition task (core 1), UI task (core 0), EasyCAT glue |
| `lib/` | firmware modules, see `lib/README.md` |
| `test/` | host unit tests, simulated sensor, shared test vectors |
| `esi/` | EasyCAT device description (Easy Configurator project, header, EEPROM image, ESI) |
| `tools/` | host scripts: `serial_capture.py` sends requests and checks the raw serial responses |
| `docs/` | calibration block format, TwinCAT integration, hardware verification |
| `openspec/` | specifications and design |
