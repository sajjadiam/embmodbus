#!/usr/bin/env python3
"""Generate reproducible PDU boundary and model-outcome seed inputs."""

import argparse
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    pdus = {
        "read03": bytes.fromhex("0300000001"),
        "read04": bytes.fromhex("04ff83007d"),
        "write06": bytes.fromhex("06ffffabcd"),
        "write16": bytes.fromhex("10000000020412345678"),
        "write16_max": bytes.fromhex("10ff85007bf6") + bytes(range(246)),
        "read_overflow": bytes.fromhex("03ffff0002"),
        "read_zero": bytes.fromhex("0300000000"),
        "read_large": bytes.fromhex("030000007e"),
        "write16_count": bytes.fromhex("1000000002041234"),
        "unsupported": bytes.fromhex("41"),
        "invalid_fc": bytes.fromhex("80"),
        "empty": b"",
        "oversized": b"\x03" + bytes(253),
    }
    count = 0
    for name, pdu in sorted(pdus.items()):
        for mode, unit in ((0, 255), (1, 247), (5, 0), (2, 1), (1, 248), (4, 1)):
            for model in (0, 1, 2, 3, 4, 8):
                for storage in (0, 1, 6, 3):
                    prefix = bytes((mode, unit, 0x12, 0x34, model, storage))
                    (args.output / f"{name}-{mode}-{unit}-{model}-{storage}").write_bytes(
                        prefix + pdu
                    )
                    count += 1
    print(f"PDU seed files: {count}")


if __name__ == "__main__":
    main()
