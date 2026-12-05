#!/usr/bin/env python3
"""Measure ABI object sizes and compiler-reported per-function stack usage."""

import argparse
import json
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target")
    parser.add_argument("config")
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    sizes = {}
    for line in (args.directory / "context-symbols.txt").read_text().splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[-1].startswith("probe_"):
            sizes[fields[-1][6:]] = int(fields[1], 16)
    expected = {"core", "config", "plan", "diag"}
    if args.config != "mbap":
        expected.add("port")
    if set(sizes) != expected or any(n <= 0 for n in sizes.values()):
        raise RuntimeError(f"incomplete ABI probe: {sizes}")
    records = []
    for path in sorted(args.directory.glob("*.su")):
        for line in path.read_text().splitlines():
            if not line:
                continue
            location, size, qualifier = line.rsplit("\t", 2)
            if qualifier not in ("static", "dynamic,bounded"):
                raise RuntimeError(f"unbounded or unknown stack: {line}")
            records.append({"function": location, "bytes": int(size),
                            "qualifier": qualifier})
    if not records:
        raise RuntimeError("no compiler stack usage records")
    peak = max(records, key=lambda row: row["bytes"])
    result = {"sizes": sizes, "max_reported_frame": peak, "frames": records}
    (args.directory / "resources.json").write_text(json.dumps(result, indent=2) + "\n")
    print(f"CONTEXT target={args.target} config={args.config} " +
          " ".join(f"{key}={value}" for key, value in sorted(sizes.items())))
    print(f"STACK_FRAME target={args.target} config={args.config} "
          f"bytes={peak['bytes']} function={peak['function']} entries={len(records)}")


if __name__ == "__main__":
    main()
