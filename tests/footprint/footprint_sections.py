#!/usr/bin/env python3
"""Account linked ELF section payloads by VMA/LMA, not file size."""

import argparse
import json
import re
from pathlib import Path


REGIONS = {
    "avr": ((0, 0x40000), (0x800200, 0x802200)),
    "m0plus": ((0x08000000, 0x08040000), (0x20000000, 0x20010000)),
    "m4": ((0x08000000, 0x08040000), (0x20000000, 0x20010000)),
}
SECTION = re.compile(
    r"^\s*\d+\s+(\S+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)"
    r"\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+2\*\*\d+"
)


def within(address: int, size: int, region: tuple[int, int]) -> bool:
    return region[0] <= address and address + size <= region[1]


def measure(target: str, headers: str, symbols: str, expected_crc: int) -> dict:
    flash, ram = REGIONS[target]
    sections = []
    lines = headers.splitlines()
    for i, line in enumerate(lines):
        match = SECTION.match(line)
        if match is None:
            continue
        name, size, vma, lma = match.groups()
        size, vma, lma = (int(value, 16) for value in (size, vma, lma))
        if i + 1 == len(lines):
            raise ValueError(f"missing section flags: {name}")
        flags = {flag.strip() for flag in lines[i + 1].split(",")}
        if not size or "ALLOC" not in flags:
            continue
        in_ram = within(vma, size, ram)
        in_flash = within(vma, size, flash)
        if in_ram == in_flash:
            raise ValueError(f"unknown VMA region: {name}")
        load = "LOAD" in flags and "CONTENTS" in flags
        if load and not within(lma, size, flash):
            raise ValueError(f"unknown LMA region: {name}")
        if in_flash and not load:
            raise ValueError(f"non-loadable flash section: {name}")
        sections.append({
            "name": name, "size": size, "vma": vma, "lma": lma,
            "flash_load": load, "ram": in_ram,
        })
    if not sections or not any(s["flash_load"] for s in sections):
        raise ValueError("no allocated flash payload")
    flash_load = [s for s in sections if s["flash_load"]]
    flash_bytes = sum(s["size"] for s in flash_load)
    flash_span = max(s["lma"] + s["size"] for s in flash_load) - flash[0]
    ram_init = sum(s["size"] for s in sections if s["ram"] and s["flash_load"])
    ram_zero = sum(s["size"] for s in sections if s["ram"] and not s["flash_load"])
    for ranges in ([ (s["lma"], s["lma"] + s["size"]) for s in flash_load],
                   [ (s["vma"], s["vma"] + s["size"]) for s in sections]):
        ordered = sorted(ranges)
        if any(a[1] > b[0] for a, b in zip(ordered, ordered[1:])):
            raise ValueError("overlapping allocated sections")
    tables = [line.split() for line in symbols.splitlines()
              if line.split() and line.split()[-1] == "crc_table"]
    crc_region = "absent"
    if expected_crc:
        if len(tables) != 1 or len(tables[0]) < 5:
            raise ValueError("missing or ambiguous crc_table")
        row = tables[0]
        address, size = int(row[0], 16), int(row[-2], 16)
        if size != expected_crc:
            raise ValueError(f"CRC table size {size} != {expected_crc}")
        if within(address, size, ram):
            crc_region = "ram"
        elif within(address, size, flash):
            crc_region = "flash"
        else:
            raise ValueError("CRC table outside memory regions")
        if not any(s["name"] == row[-3] and s["vma"] <= address
                   and address + size <= s["vma"] + s["size"]
                   for s in sections):
            raise ValueError("CRC table outside declared section")
    elif tables:
        raise ValueError("unexpected CRC table")
    return {
        "flash_payload": flash_bytes, "flash_span": flash_span,
        "ram_initialized": ram_init, "ram_uninitialized": ram_zero,
        "crc_table_bytes": expected_crc, "crc_table_region": crc_region,
        "sections": sections,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=REGIONS)
    parser.add_argument("config")
    parser.add_argument("directory", type=Path)
    parser.add_argument("expected_crc", type=int, choices=(0, 32, 512))
    args = parser.parse_args()
    result = measure(args.target, (args.directory / "sections.txt").read_text(),
                     (args.directory / "symbols.txt").read_text(), args.expected_crc)
    (args.directory / "footprint.json").write_text(json.dumps(result, indent=2) + "\n")
    print(f"FOOTPRINT target={args.target} config={args.config} " +
          " ".join(f"{key}={value}" for key, value in result.items()
                   if key != "sections"))


if __name__ == "__main__":
    main()
