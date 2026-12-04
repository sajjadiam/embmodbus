#!/usr/bin/env python3
"""Create deterministic initial CRC fuzz inputs, without mutating tracked files."""

import argparse
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    vectors = {
        "empty_default": (0xFFFF, b""),
        "empty_zero": (0, b""),
        "check_123456789": (0xFFFF, b"123456789"),
        "rtu_read_request": (0xFFFF, bytes.fromhex("010300000002")),
        "rtu_read_complete": (0xFFFF, bytes.fromhex("010300000002c40b")),
        "rtu_write_request": (0xFFFF, bytes.fromhex("010600001234")),
        "single_zero": (0x1234, b"\x00"),
        "single_ff": (0x4321, b"\xff"),
        "maximum_zero": (0, bytes(256)),
        "maximum_ff": (0xFFFF, b"\xff" * 256),
        "maximum_ramp": (0xA55A, bytes(range(256))),
        "maximum_alternating": (0x5AA5, b"\x55\xaa" * 128),
    }
    for name, (seed, payload) in sorted(vectors.items()):
        (args.output / name).write_bytes(seed.to_bytes(2, "big") + payload)
    print(f"CRC seed files: {len(vectors)}")


if __name__ == "__main__":
    main()
