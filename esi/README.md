# EtherCAT device description

Generated with Easy Configurator V4.3 from `SENM3DX.prj` (2026-12-01):

- `SENM3DX.prj` - Easy Configurator project (PDO definition)
- `SENM3DX.h` - PDO buffer definitions included by the firmware (`src/ecat_port.cpp`, which
  checks every field's size and offset against the spec with `static_assert`)
- `SENM3DX.bin` - EEPROM image for the EasyCAT board (LAN9252), loaded with Easy Configurator
- `SENM3DX.xml` - ESI for TwinCAT (see `docs/twincat-integration.md`)

Input PDO 33 bytes, output PDO 6 bytes, layout as in the `ethercat-interface` spec. After
changing the PDOs, regenerate all four files together and reload the EEPROM.
