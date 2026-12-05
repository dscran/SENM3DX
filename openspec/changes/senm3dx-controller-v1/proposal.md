# Proposal

## Why

The existing sketch reads the Senis SENM3Dx 3D Hall sensor and shows values on an OLED, but it has no working EtherCAT data exchange, applies no per-sensor calibration, and runs everything in one loop that cannot sustain the 1 kHz rate a TwinCAT PLC needs for logging. This change defines the first complete controller firmware: a sensor front-end that delivers calibrated field values to the PLC at 1 kHz, keeps a usable local display and three-button panel, and reads calibration data that travels with the sensor rather than with the controller.

## What Changes

- New controller firmware for ESP32 + EasyCAT (LAN9252) + SSD1306 128x64 OLED + three push buttons, connected to a SENM3Dx over SPI (2.8 MHz, through the existing level shifter). The existing sketch is used only as a functional reference; it is replaced, not refactored.
- Free-running 1 kHz acquisition of X/Y/Z field and temperature, with a sample counter and data-valid flag published to the PLC.
- Conversion of raw ADC counts to mT and degC using a calibration block stored in the sensor chip's spare EEPROM, falling back to nominal datasheet values when the block is absent or corrupt.
- Definition of that calibration block format as a contract shared with a separate (Python) calibration project.
- EtherCAT process data (PDO only) with an edge-triggered command handshake (counter / acknowledge / mask) for gain and channel enable. Panel and PLC have equal authority: last writer wins.
- Front panel on the second CPU core at 10 Hz: FIELD, RAW, PLOT (single-axis trend) and INFO pages; buttons for axis select, gain cycle (including channel OFF), and page select.
- Sensor probe, identification and fault detection at startup and during operation, using read-only SPI access.

### Non-goals

- Calibration procedure and writing calibration data to the sensor. This is a separate project running on separate hardware (Raspberry Pi); the controller only reads the block.
- SPI passthrough / service interface for external tools (the SPI layer must not preclude adding it later).
- Automatic gain ranging.
- Hot-plugging the sensor. Connecting or disconnecting the sensor while powered is not supported; hardware for it (presence pin, load switch) may come in a later board revision.
- CoE / SDO mailbox access (not available with EasyCAT).
- Persisting operating settings (gain, channel enable, page) in the controller.

## Capabilities

### New Capabilities

- `sensor-interface`: SPI access to the SENM3Dx, 1 kHz acquisition of ADC and status data, gain and channel control respecting the ASIC busy flag, sensor probe/identification and loss detection.
- `field-conversion`: Conversion of raw counts to magnetic field (mT) and temperature (degC) using calibration coefficients or nominal fallbacks; handling of disabled channels and overrange.
- `sensor-calibration-block`: Layout, encoding and integrity rules of the calibration data stored in the SENM3Dx spare EEPROM; shared contract between the controller (reader) and the calibration project (writer).
- `ethercat-interface`: EtherCAT process data image, data-valid semantics, and the command handshake by which the PLC sets gain and channel enable.
- `front-panel`: OLED pages, trend plot, button mapping, and how panel commands and status are presented.

### Modified Capabilities

None (no existing specs).

## Impact

- **Code**: `SENM3DX.ino`, `SenisM3Dx.h/.cpp` are rewritten; `EtherCAT_interface.h` is regenerated with Easy Configurator for the new PDO layout, together with the matching ESI file for TwinCAT.
- **Dependencies**: ESP32 Arduino core (or equivalent, see design), EasyCAT library, Adafruit SSD1306/GFX.
- **External systems**: TwinCAT project must import the new ESI and implement the command handshake; the calibration project must write blocks per `sensor-calibration-block`.
- **Hardware**: No changes required. Documents existing assumptions: bidirectional level shifter verified at 2.8 MHz, no sensor-presence signal.
