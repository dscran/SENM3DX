"""Generate the calibration block test vectors (spec: sensor-calibration-block).

Each vector is a 60-byte image of sensor EEPROM 0x180-0x1BB (`<name>.bin`) plus the expected
reader result (`<name>.json`). The firmware tests and the Python calibration project both use
these files, so a change here changes the contract.

The valid block encodes the Senis calibration.cfg of the reference sensor
(threeDhall_sw/config/calibration.cfg). Run from any directory:

    python3 test/vectors/calblock/generate.py
"""

import json
import struct
from datetime import date
from pathlib import Path

OUTPUT_DIR = Path(__file__).parent

BLOCK_LENGTH = 60
MAGIC = b"M3"
VERSION = 1
ADC_MIDSCALE = 32768
SENS_UNIT = 1e-5
TEMP_SENS_UNIT = 0.01
EPOCH = date(1970, 1, 1)

# little-endian: magic, version, length, cal_date, offset[4][3], sens[4][3], temp_zero, temp_sens
PAYLOAD_FORMAT = "<2sBBH12h12hHH"
CRC_FORMAT = "<H"

AXES = ("x", "y", "z")
# index = sensor gain code: 0 = G3000, 1 = G1500, 2 = G150, 3 = G15
GAIN_NAMES = ("G3000", "G1500", "G150", "G15")
NOMINAL_SENS = (1000.0, 550.0, 60.0, 6.0)  # counts/mT

# Senis calibration.cfg values, per gain code, axes X, Y, Z
CFG_ADC_OFFSETS = (
    (32786.7, 32689.0, 32530.3),
    (32720.3, 32687.7, 32596.8),
    (32602.9, 32646.6, 32633.7),
    (32600.8, 32648.5, 32648.1),
)
CFG_SENSITIVITIES = (  # diagonal sxx, syy, szz; counts/mT
    (1083.0, 1083.0, 1049.0),
    (596.0, 596.7, 577.5),
    (65.3, 65.2, 62.5),
    (6.61, 6.60, 6.35),
)
CFG_TEMP_OFFSET = 19901.97  # counts at 0 degC
CFG_TEMP_SENS = 172.61  # counts/degC
CAL_DATE = date(2026, 11, 12)

FLIPPED_BYTE_INDEX = 20  # offset[2][Y], inside the CRC-covered range
OVERSIZE_LENGTH = 121


def crc16_ccitt_false(data: bytes) -> int:
    """CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR.

    Written out bitwise so the vectors do not depend on the library used to check them.
    """
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc <<= 1
            if crc & 0x10000:
                crc ^= 0x1021
        crc &= 0xFFFF
    return crc


def encode_offset(adc_offset: float) -> int:
    return round(adc_offset - ADC_MIDSCALE)


def encode_sens(sensitivity: float, nominal: float) -> int:
    return round((sensitivity / nominal - 1) / SENS_UNIT)


def encoded_fields() -> dict:
    """Integer field values of the valid block, as stored."""
    offsets = [[encode_offset(value) for value in row] for row in CFG_ADC_OFFSETS]
    sens = [
        [encode_sens(value, nominal) for value in row]
        for row, nominal in zip(CFG_SENSITIVITIES, NOMINAL_SENS)
    ]
    return {
        "magic": MAGIC.decode(),
        "version": VERSION,
        "length": BLOCK_LENGTH,
        "cal_date_days": (CAL_DATE - EPOCH).days,
        "cal_date": CAL_DATE.isoformat(),
        "offset": offsets,
        "sens": sens,
        "temp_zero": round(CFG_TEMP_OFFSET),
        "temp_sens": round(CFG_TEMP_SENS / TEMP_SENS_UNIT),
    }


def pack_payload(fields: dict, version: int, length: int) -> bytes:
    flat_offsets = [value for row in fields["offset"] for value in row]
    flat_sens = [value for row in fields["sens"] for value in row]
    return struct.pack(
        PAYLOAD_FORMAT,
        MAGIC,
        version,
        length,
        fields["cal_date_days"],
        *flat_offsets,
        *flat_sens,
        fields["temp_zero"],
        fields["temp_sens"],
    )


def append_crc(payload: bytes) -> bytes:
    return payload + struct.pack(CRC_FORMAT, crc16_ccitt_false(payload))


def effective_coefficients(fields: dict) -> dict:
    """Coefficients a reader derives from the block (field-conversion spec)."""
    sens = [
        [nominal * (1 + value * SENS_UNIT) for value in row]
        for row, nominal in zip(fields["sens"], NOMINAL_SENS)
    ]
    return {
        "offset_counts": fields["offset"],
        "sens_counts_per_mT": sens,
        "temp_zero_counts": fields["temp_zero"],
        "temp_sens_counts_per_degC": fields["temp_sens"] * TEMP_SENS_UNIT,
    }


def flip_byte(block: bytes, index: int) -> bytes:
    corrupted = bytearray(block)
    corrupted[index] ^= 0x01
    return bytes(corrupted)


def build_vectors() -> dict[str, tuple[bytes, dict]]:
    fields = encoded_fields()
    valid = append_crc(pack_payload(fields, VERSION, BLOCK_LENGTH))
    valid_expected = {
        "classification": "valid",
        "fields": fields | {"crc": crc16_ccitt_false(valid[:-2])},
        "coefficients": effective_coefficients(fields),
    }
    return {
        "valid": (valid, valid_expected),
        "erased": (bytes(BLOCK_LENGTH), {"classification": "absent"}),
        "flipped_byte": (
            flip_byte(valid, FLIPPED_BYTE_INDEX),
            {
                "classification": "corrupt",
                "note": f"byte {FLIPPED_BYTE_INDEX} XOR 0x01",
            },
        ),
        "version2": (
            append_crc(pack_payload(fields, 2, BLOCK_LENGTH)),
            {"classification": "corrupt", "note": "version 2 with matching CRC"},
        ),
        "length121": (
            append_crc(pack_payload(fields, VERSION, OVERSIZE_LENGTH)),
            {"classification": "corrupt", "note": "declared length 121 > 120"},
        ),
    }


def main() -> None:
    for name, (block, expected) in build_vectors().items():
        assert len(block) == BLOCK_LENGTH
        (OUTPUT_DIR / f"{name}.bin").write_bytes(block)
        expected_json = json.dumps(expected, indent=2) + "\n"
        (OUTPUT_DIR / f"{name}.json").write_text(expected_json)
        print(f"{name}: {expected['classification']}")


if __name__ == "__main__":
    main()
