#!/usr/bin/env python3
"""Generate deterministic transaction and ownership scenarios."""
import argparse
from pathlib import Path


def step(which: int, op: int, *args: int) -> bytes:
    return bytes([2 * op + which, *args, *([0] * (7 - len(args)))])


def submit(which: int, fc: int, unit: int = 1, address: int = 0) -> bytes:
    return step(which, 0, fc, unit, 0x12, 0x34, address, 0xab, 0xcd)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    out = parser.parse_args().directory
    out.mkdir()
    count = 0
    for which in range(2):
        other = which ^ 1
        for fc in range(6):
            for unit in range(3):
                for reserve in range(6):
                    for publish in range(3):
                        for model in range(3):
                            seq = [
                                submit(which, fc, unit, count % 10),
                                step(which, 2, reserve, publish, model),
                                submit(other, 2),
                                step(other, 2),
                                step(which, 2),
                                submit(which, 3),
                                step(which, 2),
                                step(which, 5),
                                step(which, 2),
                                step(which, 6),
                                submit(which, 2),
                                step(which, 2),
                                step(which, 2),
                                step(other, 5),
                                submit(other, 0),
                                step(other, 2),
                            ]
                            (out / f"case_{count:04d}").write_bytes(b"".join(seq))
                            count += 1
        (out / f"rx_fault_{which}").write_bytes(
            submit(which, 2) + step(which, 7) + step(which, 2)
            + submit(which, 2) + step(which, 2)
        )
        count += 1
    print(f"Server seed files: {count}")


if __name__ == "__main__":
    main()
