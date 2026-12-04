"""Unit tests for the narrowly scoped LLVM coverage correction."""

import tempfile
import unittest
from pathlib import Path

from coverage_policy import PDU, SWITCH, llvm_gap_lines, meets_gate


class CoveragePolicyTest(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.path = self.root / PDU
        self.path.parent.mkdir()
        self.path.write_text(SWITCH)
        self.directives = {i for i, line in enumerate(SWITCH.splitlines(), 1)
                           if line.startswith("#")}
        self.data = {PDU: (146, 154, 138, 138)}
        self.missed = {PDU: self.directives.copy()}

    def test_exact_gap(self) -> None:
        self.assertEqual(len(llvm_gap_lines(self.root, self.data, self.missed)), 8)
        self.assertFalse(meets_gate(879, 929, 540, 580))
        self.assertTrue(meets_gate(879, 929, 540, 580, 8))

    def test_changed_source(self) -> None:
        self.path.write_text(SWITCH.replace("return true;", "return false;", 1))
        self.assertEqual(llvm_gap_lines(self.root, self.data, self.missed), set())

    def test_uncovered_case(self) -> None:
        self.missed[PDU].remove(min(self.directives))
        self.missed[PDU].add(5)
        self.assertEqual(llvm_gap_lines(self.root, self.data, self.missed), set())

    def test_uncovered_branch(self) -> None:
        self.data[PDU] = (146, 154, 137, 138)
        self.assertEqual(llvm_gap_lines(self.root, self.data, self.missed), set())

    def test_report_mismatch(self) -> None:
        self.missed[PDU].pop()
        with self.assertRaises(RuntimeError):
            llvm_gap_lines(self.root, self.data, self.missed)

    def test_thresholds(self) -> None:
        self.assertTrue(meets_gate(95, 100, 90, 100))
        self.assertFalse(meets_gate(94, 100, 90, 100))
        self.assertFalse(meets_gate(95, 100, 89, 100))
        with self.assertRaises(ValueError):
            meets_gate(95, 100, 90, 100, 6)


if __name__ == "__main__":
    unittest.main()
