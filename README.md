# SENM3Dx controller

Firmware for an ESP32 controller that reads a Senis SENM3Dx 3D Hall sensor at 1 kHz and
publishes calibrated field values to a TwinCAT PLC over EtherCAT (EasyCAT), with a local OLED
display and three buttons.

## Hardware

| Part | Connection |
|---|---|
| ESP32-WROOM (esp32dev) | |
| SENM3Dx v2 sensor | HSPI: SCLK 14, MISO 12, MOSI 13, CS 15; SPI mode 1, 7.8 MHz, through a bidirectional level shifter |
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
pio device monitor                  # serial console, 115200 baud
pio test -e native                  # host unit tests of the pure modules
```

The firmware version (`git describe --always --dirty`) is printed at startup and shown on the
INFO page.

Debug build with fault injection on the serial console (`f` toggles implausible sensor frames,
`h` hangs the acquisition task to trigger the watchdog, `q` floods the panel command queue,
`r` prints one raw burst frame and one raw 64-byte EEPROM read frame in hex, `b` prints the raw
button pin levels for 3 s; every debounced button press is logged):

```sh
pio run -e esp32_debug -t upload && pio device monitor
```

Calibration block test vectors (`test/vectors/calblock/`) are regenerated with
`python3 test/vectors/calblock/generate.py`.

## Project layout

| Path | Contents |
|---|---|
| `src/` | startup, acquisition task (core 1), UI task (core 0), EasyCAT glue |
| `lib/` | firmware modules, see `lib/README.md` |
| `test/` | host unit tests, simulated sensor, shared test vectors |
| `esi/` | EasyCAT device description (Easy Configurator project, header, EEPROM image, ESI) |
| `docs/` | calibration block format, TwinCAT integration, hardware verification |
| `openspec/` | specifications and design |
