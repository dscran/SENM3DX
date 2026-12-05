# EasyCAT library (vendored)

- Version: EasyCAT V2.1 (AB&T Tecnologie Informatiche, files dated 2024-12-10)
- Source: `EasyCAT_2.1.zip` as downloaded from the AB&T EasyCAT site, local copy at `~/Documents/src/arduino/EasyCAT/EasyCAT_2.1.zip`
- Contents: `EasyCAT.h`, `EasyCAT.cpp`, `keywords.txt` unchanged; `examples/` omitted.

The library is header-only: all code is in `EasyCAT.h`, and `EasyCAT.cpp` contains only comments.
`CUSTOM` and the Easy Configurator PDO header must come before `#include <EasyCAT.h>`,
so exactly one translation unit (`src/ecat_port.cpp`) may include it.
