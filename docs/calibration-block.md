# SENM3Dx calibration block

The controller reads per-sensor calibration from a block in the SENM3Dx spare EEPROM, so the
calibration travels with the sensor. This document is the contract for the calibration project,
which writes the block. The normative definition is
`openspec/specs/sensor-calibration-block/spec.md` (until archived:
`openspec/changes/senm3dx-controller-v1/specs/sensor-calibration-block/spec.md`).

## Location

The ASIC EEPROM has 256 bytes, which the datasheet numbers 0x100-0x1FF. On SPI, the EEPROM is
selected by bit 0 of the command byte (`0x81` read, `0x01` write), and the address byte carries
the low 8 bits: block start 0x180 is sent as `0x81 0x80`.

| Datasheet address | SPI address byte | Content |
|---|---|---|
| 0x100-0x17F | 0x00-0x7F | ASIC configuration (Senis) - do not touch |
| **0x180-0x1F7** | **0x80-0xF7** | **calibration block (max 120 bytes; v1 uses 60)** |
| 0x1F8-0x1FD | 0xF8-0xFD | chip ID (written by Senis tooling) |
| 0x1FE | 0xFE | ASIC key, 0xA5 = EEPROM active |
| 0x1FF | 0xFF | ASIC checksum |

## Version 1 layout

All multi-byte fields are little-endian. Per-axis arrays are ordered X, Y, Z. Per-gain arrays are
indexed by the 2-bit gain code: 0 = G3000 (+/-20 mT), 1 = G1500 (+/-40 mT), 2 = G150 (+/-400 mT),
3 = G15 (+/-4000 mT).

| Offset | Size | Field | Encoding |
|---|---|---|---|
| 0 | 2 | magic | ASCII "M3" (0x4D, 0x33) |
| 2 | 1 | version | 1 |
| 3 | 1 | length | total block length incl. CRC: 60 |
| 4 | 2 | cal_date | uint16, days since 1970-01-01 |
| 6 | 24 | offset[gain][axis] | int16, zero-field ADC count minus 32768 |
| 30 | 24 | sens[gain][axis] | int16, sensitivity deviation from nominal, units of 1e-5 |
| 54 | 2 | temp_zero | uint16, temperature ADC count at 0 degC |
| 56 | 2 | temp_sens | uint16, temperature sensitivity in 0.01 count/degC |
| 58 | 2 | crc | CRC-16/CCITT-FALSE over bytes 0-57 |

Entry `[gain][axis]` of a table is at `base + 2 * (3 * gain + axis)`; for example the offset for
axis Y at gain code 2 is at byte 6 + 2 * 7 = 20.

## Encoding

Nominal sensitivities, per gain code 0-3: 1000, 550, 60, 6 counts/mT.

| Quantity | Stored as |
|---|---|
| zero-field count `N0` | `offset = round(N0 - 32768)` |
| sensitivity `S` (counts/mT) | `sens = round((S / S_nominal - 1) * 1e5)` |
| temperature count at 0 degC `T0` | `temp_zero = round(T0)` |
| temperature sensitivity `St` (counts/degC) | `temp_sens = round(St * 100)` |

The controller converts with

```
S_eff  = S_nominal * (1 + sens * 1e-5)
B [mT] = (raw - (32768 + offset)) / S_eff
T [degC] = (raw_T - temp_zero) / (temp_sens * 0.01)
```

Range: `sens` covers -32.8 % to +32.8 % around nominal; `offset` covers the full ADC range.
Example: 1083.0 counts/mT at G3000 is stored as 8300; 19901.97 counts at 0 degC and 172.61
counts/degC are stored as 19902 and 17261.

## Validity

A block is

- **absent** if the magic is not "M3" (an erased EEPROM reads 0x00 or 0xFF),
- **corrupt** if the magic matches but the version is not 1, the length is not 60, or the CRC
  does not match,
- **valid** otherwise.

Absent and corrupt blocks make the controller use nominal coefficients and report the status.
A future version 2 is reported as corrupt by version 1 readers.

## CRC and ASIC checksum in Python

CRC-16/CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF, no reflection, no final XOR.
Check value for ASCII `123456789` is 0x29B1. `binascii.crc_hqx` with initial value 0xFFFF
computes exactly this CRC.

```python
import binascii
import struct

BLOCK_LENGTH = 60
CRC_OFFSET = BLOCK_LENGTH - 2


def block_crc(block: bytes) -> int:
    """CRC-16/CCITT-FALSE over the block without its CRC field."""
    return binascii.crc_hqx(block[:CRC_OFFSET], 0xFFFF)


def with_crc(block_without_crc: bytes) -> bytes:
    """Append the CRC (little-endian) to a 58-byte block body."""
    return block_without_crc + struct.pack("<H", block_crc(block_without_crc))


def has_valid_crc(block: bytes) -> bool:
    (stored,) = struct.unpack_from("<H", block, CRC_OFFSET)
    return stored == block_crc(block)


def asic_checksum(eeprom: bytes) -> int:
    """Value for 0x1FF: makes the byte sum of all 256 EEPROM bytes 0 modulo 256.

    `eeprom` is the full 256-byte image; its last byte (the old checksum) is ignored.
    """
    return -sum(eeprom[:255]) & 0xFF
```

The datasheet and the Senis library compute the checksum as `256 - (sum % 256)`, which gives 256
instead of 0 when the sum is already a multiple of 256. `-sum & 0xFF` is the same value in all
other cases.

## Writer obligations

1. **Back up the full EEPROM** (all 256 bytes) before writing, and keep the backup with the
   sensor's calibration records.
2. Write only 0x180-0x1F7 (SPI 0x80-0xF7). Do not touch the ASIC configuration, the chip ID or
   anything else.
3. Afterwards update the ASIC checksum at 0x1FF so the ASIC still accepts its EEPROM. If the key
   at 0x1FE was already 0xA5, leave it; do not set the key on a sensor where it was not set.
4. Read the block back and check it against what was written.
5. Power-cycle the sensor and check the status register (0x3F): bit 0 (EEPROM checksum error)
   and bit 1 (EEPROM key invalid) must both be 0.

The controller never writes the EEPROM; it reads the block once per sensor identification.

## Test vectors

`test/vectors/calblock/` holds 60-byte images of 0x180-0x1BB with the expected reader result.
Use them in the calibration project's tests too.

| File | Expected | Content |
|---|---|---|
| `valid.bin` | valid | reference sensor values from Senis `calibration.cfg`, dated 2026-11-12; `valid.json` has all decoded fields and the derived coefficients |
| `erased.bin` | absent | all 0x00 |
| `flipped_byte.bin` | corrupt | `valid.bin` with byte 20 XOR 0x01 |
| `version2.bin` | corrupt | version 2, CRC recomputed |
| `length121.bin` | corrupt | declared length 121 |

`generate.py` in the same directory regenerates them; its CRC is written out bitwise, so it is
independent of `binascii`. The CRC of `valid.bin` is 0xB6F6.
