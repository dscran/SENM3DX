# Spec Delta

## Purpose

Defines the calibration data block stored in the SENM3Dx spare EEPROM, so that calibration travels with the sensor. It is the contract between the controller, which reads the block, and the separate calibration project, which writes it.

## ADDED Requirements

### Requirement: Block location
The calibration block SHALL start at sensor EEPROM address 0x180 and SHALL NOT extend beyond 0x1F7. Addresses 0x1F8-0x1FD (chip ID), 0x1FE (ASIC key) and 0x1FF (ASIC checksum) SHALL NOT be part of the block.

#### Scenario: Maximum size
- **WHEN** a block declares a total length greater than 120 bytes
- **THEN** readers treat the block as corrupt

### Requirement: Byte order and axis/gain indexing
All multi-byte fields SHALL be little-endian. Per-axis arrays SHALL be ordered X, Y, Z. Per-gain arrays SHALL be indexed by the sensor's 2-bit gain code: 0 = gain 3000 (+/-20 mT), 1 = gain 1500 (+/-40 mT), 2 = gain 150 (+/-400 mT), 3 = gain 15 (+/-4000 mT).

#### Scenario: Indexing an offset entry
- **WHEN** a reader looks up the offset for axis Y at gain code 2
- **THEN** it reads the int16 at byte offset 6 + 2 * (2 * 3 + 1) = 20 of the block

### Requirement: Version 1 layout
A version 1 block SHALL be 60 bytes long and SHALL contain header, calibration date, per-gain per-axis offsets and sensitivities, temperature coefficients and CRC at the exact offsets given in the layout scenario.

#### Scenario: Layout
- **WHEN** a version 1 block is written or read
- **THEN** its fields are at these byte offsets within the block:

| Off | Size | Field | Encoding |
|---|---|---|---|
| 0 | 2 | magic | ASCII "M3" (0x4D, 0x33) |
| 2 | 1 | version | 1 |
| 3 | 1 | length | total block length in bytes, incl. CRC (60 for v1) |
| 4 | 2 | cal_date | uint16, days since 1970-01-01 |
| 6 | 24 | offset[gain][axis] | int16, zero-field ADC count minus 32768 |
| 30 | 24 | sens[gain][axis] | int16, sensitivity deviation from nominal in units of 1e-5 |
| 54 | 2 | temp_zero | uint16, ADC count at 0 degC |
| 56 | 2 | temp_sens | uint16, temperature sensitivity in 0.01 count/degC |
| 58 | 2 | crc | CRC-16, see integrity requirement |

#### Scenario: Sensitivity encoding
- **WHEN** a calibration finds 1083.0 counts/mT for axis X at gain code 0 (nominal 1000)
- **THEN** sens[0][X] is stored as 8300

#### Scenario: Temperature encoding
- **WHEN** a calibration finds 19902 counts at 0 degC and 172.61 counts/degC
- **THEN** temp_zero is 19902 and temp_sens is 17261

### Requirement: Nominal sensitivities
The nominal sensitivities that `sens` is relative to SHALL be 1000, 550, 60 and 6 counts/mT for gain codes 0, 1, 2 and 3. Effective sensitivity SHALL be nominal * (1 + sens * 1e-5).

#### Scenario: Zero deviation
- **WHEN** sens[3][Z] is 0
- **THEN** the effective sensitivity for axis Z at gain 15 is 6 counts/mT

### Requirement: Block integrity
The `crc` field SHALL be CRC-16/CCITT-FALSE (polynomial 0x1021, initial value 0xFFFF, no reflection, no final XOR) computed over bytes 0 to length-3 of the block. A block SHALL be considered valid only if the magic matches, version is 1, length is 60, and the CRC matches.

#### Scenario: Valid block
- **WHEN** magic, version, length and CRC all match
- **THEN** the block is valid

#### Scenario: Corrupted byte
- **WHEN** any byte within the CRC-covered range differs from what was written
- **THEN** the CRC check fails and the block is corrupt

### Requirement: Absent versus corrupt
A block whose magic does not match SHALL be classified as absent. A block whose magic matches but fails any other validity check (including an unsupported version) SHALL be classified as corrupt.

#### Scenario: Erased EEPROM
- **WHEN** addresses 0x180-0x181 read 0x00 0x00
- **THEN** the block is classified as absent

#### Scenario: Future version
- **WHEN** magic matches and version is 2
- **THEN** the block is classified as corrupt by a version 1 reader

### Requirement: Writer obligations
A writer SHALL NOT modify EEPROM outside 0x180-0x1F7 except to update the ASIC checksum at 0x1FF (and the key at 0x1FE if it was already set) so that the ASIC still accepts its EEPROM after the block is written.

#### Scenario: ASIC EEPROM remains valid
- **WHEN** a writer stores a calibration block on a sensor whose ASIC EEPROM was valid
- **THEN** after the next power-up the sensor's status register reports no EEPROM checksum error and no invalid key
