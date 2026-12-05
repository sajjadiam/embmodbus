#!/usr/bin/env python3
"""Synthetic section accounting controls."""
import unittest
from footprint_sections import measure


class AccountingTests(unittest.TestCase):
    def setUp(self) -> None:
        self.headers = (
            " 0 .text 00000100 00000000 00000000 00000094 2**1\n"
            " CONTENTS, ALLOC, LOAD, READONLY, CODE\n"
            " 1 .data 00000020 00800200 00000100 00000194 2**0\n"
            " CONTENTS, ALLOC, LOAD, DATA\n"
            " 2 .bss 00000008 00800220 00800220 000001b4 2**0\n"
            " ALLOC\n"
        )
        self.symbols = "00800200 l O .data 00000020 crc_table\n"

    def test_initialized_table_counts_twice(self) -> None:
        result = measure("avr", self.headers, self.symbols, 32)
        self.assertEqual(result["flash_payload"], 288)
        self.assertEqual(result["flash_span"], 288)
        self.assertEqual(result["ram_initialized"], 32)
        self.assertEqual(result["ram_uninitialized"], 8)
        self.assertEqual(result["crc_table_region"], "ram")

    def test_gap(self) -> None:
        result = measure("avr", self.headers.replace("00000100 00000194",
                         "00000110 00000194"), self.symbols, 32)
        self.assertEqual(result["flash_payload"], 288)
        self.assertEqual(result["flash_span"], 304)

    def test_wrong_table_size(self) -> None:
        with self.assertRaises(ValueError):
            measure("avr", self.headers, self.symbols, 512)

    def test_unknown_region(self) -> None:
        with self.assertRaises(ValueError):
            measure("avr", self.headers.replace("00800220", "00900220"),
                    self.symbols, 32)

    def test_overlap(self) -> None:
        with self.assertRaises(ValueError):
            measure("avr", self.headers.replace("00000100 00000194",
                    "000000f0 00000194"), self.symbols, 32)


if __name__ == "__main__":
    unittest.main()
