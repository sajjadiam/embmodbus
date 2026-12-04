#!/usr/bin/env python3
"""Deterministic MBAP stream and timeout boundary seeds."""

import argparse
from pathlib import Path


def raw(payload: bytes) -> bytes:
    return b"\x00" + len(payload).to_bytes(2, "big") + payload


def frame(pdu: bytes, tid: int = 0x1234, unit: int = 255) -> bytes:
    return (tid.to_bytes(2, "big") + b"\x00\x00" +
            (len(pdu) + 1).to_bytes(2, "big") + bytes((unit,)) + pdu)


def generated(pdu: bytes, cut: int, flags: int, op: int = 3) -> bytes:
    return bytes((op, len(pdu) - 1, cut, flags, 0x12, 0x34, 255)) + pdu


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    pdu = bytes.fromhex("0600001234")
    good = frame(pdu)
    maximum = bytes(range(253))
    cases = {
        "empty": b"",
        "empty_feed": b"\x05",
        "minimum": generated(b"\x41", 0, 0),
        "maximum": generated(maximum, 255, 0),
        "seal_minimum": generated(b"\x41", 0, 0, 4),
        "seal_maximum": generated(maximum, 0, 0, 4),
        "split_header": raw(good[:3]) + raw(good[3:]),
        "split_body": raw(good[:7]) + raw(good[7:]),
        "coalesced": raw(good + good) + b"\x05\x02" + raw(good),
        "large_stream": raw(frame(maximum) + good + good),
        "pending_tick": raw(good) + b"\x01\x03\x05\x02",
        "deadline_feed": generated(pdu, 3, 8),
        "deadline_check": raw(good[:1]) + b"\x01\x02\x06" + raw(good),
        "deadline_before": raw(good[:1]) + b"\x01\x01" + raw(good[1:]),
        "bad_pid": generated(pdu, 3, 1),
        "bad_len_zero": raw(bytes.fromhex("123400000000") + good),
        "bad_len_one": generated(pdu, 6, 2),
        "bad_len_255": generated(pdu, 2, 4),
        "bad_len_65535": raw(bytes.fromhex("12340000ffff") + good),
        "reset_partial": raw(good[:7]) + b"\x06" + raw(good),
    }
    count = 0
    for name, sequence in sorted(cases.items()):
        for damage in range(4):
            for timeout in (0, 7, 2):
                for unit, cut in ((0, 0), (1, 5), (255, 11)):
                    prefix = bytes((0x12, 0x34, unit, 0xff, 0xff,
                                    0xab, 0xcd, damage, cut, timeout))
                    (args.output / f"{name}-{damage}-{timeout}-{unit}").write_bytes(
                        prefix + sequence
                    )
                    count += 1
    print(f"MBAP seed files: {count}")


if __name__ == "__main__":
    main()
