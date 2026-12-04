"""Coverage gate: preserve raw metrics and account for one LLVM mapping artifact."""

from pathlib import Path


PDU = "src/embmodbus_pdu.c"
# Exact source fragment; a changed implementation needs a new review.
SWITCH = """static bool function_enabled(uint8_t fc)
{
    switch (fc) {
#if EMBMODBUS_CFG_ENABLE_FC03
    case 0x03u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC04
    case 0x04u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC06
    case 0x06u: return true;
#endif
#if EMBMODBUS_CFG_ENABLE_FC16
    case 0x10u: return true;
#endif
    default: return false;
    }
}
"""


def llvm_gap_lines(root: Path, data: dict, missed: dict[str, set[int]]) -> set[int]:
    """Return only verified non-executable switch directive lines counted as missed."""
    if set(missed) != set(data):
        raise RuntimeError("incomplete LLVM line report")
    for name, (lc, lt, _, _) in data.items():
        if len(missed[name]) != lt - lc:
            raise RuntimeError(f"LLVM summary/show mismatch: {name}")
    source = (root / PDU).read_text()
    if source.count(SWITCH) != 1:
        return set()
    _, _, bc, bt = data[PDU]
    if bt == 0 or bc != bt:
        return set()
    first = source[:source.index(SWITCH)].count("\n") + 1
    lines = SWITCH.splitlines()
    cases = {first + i for i, line in enumerate(lines)
             if line.lstrip().startswith(("case ", "default:"))}
    if cases & missed[PDU]:
        return set()
    directives = {first + i for i, line in enumerate(lines)
                  if line.startswith("#if EMBMODBUS_CFG_ENABLE_FC") or line == "#endif"}
    return directives & missed[PDU]


def meets_gate(lc: int, lt: int, bc: int, bt: int, gap: int = 0) -> bool:
    """Integer thresholds, no branch exclusions or numerator inflation."""
    if not (0 <= lc <= lt and 0 <= bc <= bt and bt > 0 and
            0 <= gap <= lt - lc and lt > gap):
        raise ValueError("invalid coverage counts")
    return 100 * lc >= 95 * (lt - gap) and 100 * bc >= 90 * bt
