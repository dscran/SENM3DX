# Firmware modules

| Module | Contents | Host-tested |
|---|---|---|
| `senm3dx/` | SENM3Dx SPI driver: frame helpers (pure), HSPI transport, probe | frame helpers |
| `calblock/` | calibration block parsing, validation, CRC | yes |
| `conversion/` | coefficient table, raw -> mT/degC, overrange, plot envelope | yes |
| `arbiter/` | command normalisation, gain-switch state machine, state mirroring | yes |
| `ecat_pdo/` | PDO packing, command handshake | yes |
| `ui/` | page state, formatting, plot ring buffer, button debounce | yes |
| `EasyCAT/` | vendored EasyCAT V2.1 (see its README) | no |

Pure code has no Arduino headers. Source files that need the Arduino framework are wrapped
in `#ifdef ARDUINO`, so the `native` environment compiles only the pure parts of a module.
