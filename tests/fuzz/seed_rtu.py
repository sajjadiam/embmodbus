#!/usr/bin/env python3
"""Generate RTU event sequences and public-server scenario controls."""

import argparse
from pathlib import Path


def raw(payload: bytes) -> bytes:
    return b"\x00" + len(payload).to_bytes(2, "big") + payload


def generated(body: bytes, cut: int, flags: int, op: int = 5) -> bytes:
    if not 2 <= len(body) <= 254:
        raise ValueError("invalid body length")
    return bytes((op, len(body) - 2, cut, flags)) + body


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    valid = bytes.fromhex("010600001234")
    maximum = bytes(range(254))
    cases = {
        "empty": b"",
        "unsynchronized": raw(valid) + b"\x02",
        "short": b"\x02" + raw(b"\x01\x03\x00") + b"\x02",
        "crc_bad": b"\x02" + generated(valid, 3, 5),
        "pending": b"\x02" + generated(valid, 3, 4) + raw(valid) + b"\x01\x02\x04",
        "pending_fault": b"\x02" + generated(valid, 0, 4) + b"\x03\x02",
        "gap_violation": b"\x02" + generated(valid, 3, 6),
        "gap_end": b"\x02" + generated(valid, 8, 6) + b"\x04",
        "maximum": b"\x02" + generated(maximum, 128, 4) + b"\x04",
        "oversized": b"\x02" + raw(bytes(257)) + b"\x02",
        "capped": b"\x02" + raw(bytes(300)) + b"\x02",
        "split_overflow": b"\x02" + raw(bytes(256)) + raw(b"\xff") + b"\x02",
        "seal_minimum": generated(b"\x00\x7f", 0, 0, 7),
        "seal_maximum": generated(maximum, 0, 0, 7),
        "empty_feed": b"\x06\x02\x06\x01\x06",
    }
    count = 0
    for name, sequence in sorted(cases.items()):
        for kind in range(3):
            for damage in range(3):
                for cut in (0, 4, 8):
                    prefix = bytes((kind, 0x12, 0x34, damage, cut))
                    path = args.output / f"{name}-{kind}-{damage}-{cut}"
                    path.write_bytes(prefix + sequence)
                    count += 1
    print(f"RTU seed files: {count}")


if __name__ == "__main__":
    main()
