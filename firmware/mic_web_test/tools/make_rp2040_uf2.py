#!/usr/bin/env python3
"""Package a raw RP2040 flash binary as a UF2 file."""

from __future__ import annotations

import math
import struct
import sys
from pathlib import Path


RP2040_FLASH_BASE = 0x10000000
RP2040_FAMILY_ID = 0xE48BFF56
UF2_MAGIC_START0 = 0x0A324655
UF2_MAGIC_START1 = 0x9E5D5157
UF2_MAGIC_END = 0x0AB16F30
UF2_FLAG_FAMILY_ID_PRESENT = 0x00002000
UF2_PAYLOAD_SIZE = 256
UF2_BLOCK_SIZE = 512
UF2_DATA_PADDED_SIZE = 476


def make_uf2(binary: bytes) -> bytes:
    block_count = math.ceil(len(binary) / UF2_PAYLOAD_SIZE)
    blocks: list[bytes] = []

    for block_number in range(block_count):
        offset = block_number * UF2_PAYLOAD_SIZE
        payload = binary[offset : offset + UF2_PAYLOAD_SIZE]
        target_address = RP2040_FLASH_BASE + offset
        header = struct.pack(
            "<IIIIIIII",
            UF2_MAGIC_START0,
            UF2_MAGIC_START1,
            UF2_FLAG_FAMILY_ID_PRESENT,
            target_address,
            UF2_PAYLOAD_SIZE,
            block_number,
            block_count,
            RP2040_FAMILY_ID,
        )
        block = header + payload.ljust(UF2_DATA_PADDED_SIZE, b"\x00") + struct.pack("<I", UF2_MAGIC_END)
        if len(block) != UF2_BLOCK_SIZE:
            raise ValueError(f"bad UF2 block size: {len(block)}")
        blocks.append(block)

    return b"".join(blocks)


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: make_rp2040_uf2.py input.bin output.uf2", file=sys.stderr)
        return 2

    input_path = Path(sys.argv[1])
    output_path = Path(sys.argv[2])
    output_path.write_bytes(make_uf2(input_path.read_bytes()))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
