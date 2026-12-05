#!/usr/bin/env python3
"""Conservative flash/static-RAM regression limits from measured Phase 7E.1."""

import argparse
import json
from pathlib import Path

# Exact linked payloads from Footprint Run 1, bytes.
FLASH = {
    "avr": (262, 5246, 5314, 5750, 3946, 3486, 7546),
    "m0plus": (2, 3204, 3236, 3704, 2580, 2088, 4460),
    "m4": (2, 2952, 2992, 3460, 2312, 2160, 4140),
}
CONFIGS = ("baseline", "bit", "nibble", "byte", "rtu", "mbap", "bit-port")
AVR_RAM = (0, 8, 40, 520, 8, 0, 8)


def check(target: str, config: str, measurement: dict) -> None:
    if config not in CONFIGS:
        return
    index = CONFIGS.index(config)
    base = FLASH[target][index]
    # Provisional toolchain-tolerant guard, not a device capacity specification.
    limit = base + max(64, (base + 19) // 20)
    ram_limit = AVR_RAM[index] if target == "avr" else 0
    if measurement["flash_payload"] > limit or measurement["flash_span"] > limit:
        raise RuntimeError(f"flash budget exceeded: {target}/{config}, {limit}")
    if measurement["ram_initialized"] > ram_limit or measurement["ram_uninitialized"] != 0:
        raise RuntimeError(f"static RAM budget exceeded: {target}/{config}")
    print(f"FOOTPRINT_GATE_PASS target={target} config={config} "
          f"flash_limit={limit} ram_init_limit={ram_limit}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=FLASH)
    parser.add_argument("config")
    parser.add_argument("measurement", type=Path)
    args = parser.parse_args()
    check(args.target, args.config, json.loads(args.measurement.read_text()))


if __name__ == "__main__":
    main()
