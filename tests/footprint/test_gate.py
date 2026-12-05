#!/usr/bin/env python3
import unittest

from footprint_gate import check


class GateTests(unittest.TestCase):
    def test_baseline_acceptance(self) -> None:
        check("m0plus", "bit", dict(flash_payload=3204, flash_span=3204,
                                   ram_initialized=0, ram_uninitialized=0))

    def test_flash_growth(self) -> None:
        with self.assertRaises(RuntimeError):
            check("m0plus", "bit", dict(flash_payload=3204, flash_span=3500,
                                       ram_initialized=0, ram_uninitialized=0))

    def test_ram_growth(self) -> None:
        with self.assertRaises(RuntimeError):
            check("avr", "nibble", dict(flash_payload=5314, flash_span=5314,
                                        ram_initialized=41, ram_uninitialized=0))

    def test_uninitialized_growth(self) -> None:
        with self.assertRaises(RuntimeError):
            check("m4", "bit", dict(flash_payload=2952, flash_span=2952,
                                   ram_initialized=0, ram_uninitialized=1))


if __name__ == "__main__":
    unittest.main()
