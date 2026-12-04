#!/usr/bin/env python3
"""Measure host production C coverage and run per-TU static analyzers."""

import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import tempfile
from pathlib import Path

from coverage_policy import PDU, llvm_gap_lines, meets_gate


SOURCES = (
    "src/embmodbus_crc.c",
    "src/embmodbus_pdu.c",
    "src/embmodbus_rtu.c",
    "src/embmodbus_mbap.c",
    "src/embmodbus_server.c",
    "ports/rtu/embmodbus_rtu_port.c",
    "ports/posix/embmodbus_tcp_port.c",
)
TESTS = (
    "test_protocol", "test_rtu", "test_rtu_port", "test_mbap",
    "test_tcp", "test_mixed", "test_tcp_fault", "test_usb_binding",
)


def run(args: list[str], cwd: Path, **kwargs) -> subprocess.CompletedProcess:
    print("+", shlex.join(args), flush=True)
    return subprocess.run(args, cwd=cwd, check=True, text=True, **kwargs)


def capture(args: list[str], cwd: Path) -> str:
    return run(args, cwd, stdout=subprocess.PIPE).stdout


def compile_units(root: Path, build: Path) -> dict[str, dict]:
    units = {}
    for unit in json.loads((build / "compile_commands.json").read_text()):
        path = Path(unit["file"])
        if not path.is_absolute():
            path = Path(unit["directory"]) / path
        path = path.resolve()
        if not path.is_relative_to(root):
            continue
        name = path.relative_to(root).as_posix()
        if name in SOURCES:
            if name in units:
                raise RuntimeError(f"duplicate production TU: {name}")
            units[name] = unit
    if set(units) != set(SOURCES):
        raise RuntimeError(f"missing production TUs: {set(SOURCES) - set(units)}")
    return units


def command(unit: dict) -> list[str]:
    return unit["arguments"] if "arguments" in unit else shlex.split(unit["command"])


def analyze(units: dict[str, dict], compiler: str, build: Path) -> int:
    failures = 0
    for name in SOURCES:
        unit = units[name]
        argv = command(unit)
        flags = []
        skip = False
        for arg in argv[1:]:
            if skip:
                skip = False
            elif arg == "-o":
                skip = True
            elif arg not in ("-c", "--coverage", "-fprofile-instr-generate",
                              "-fcoverage-mapping"):
                flags.append(arg)
        output = build / "analyzer-output"
        if compiler == "gcc":
            args = [argv[0], *flags, "-fanalyzer", "-c", "-o", str(output)]
        else:
            args = [argv[0], *flags, "--analyze", "-Xanalyzer",
                    "-analyzer-output=text", "-o", str(output)]
        result = subprocess.run(args, cwd=unit["directory"], text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        print(f"ANALYZER {compiler} {name} exit={result.returncode}", flush=True)
        if result.stdout:
            print(result.stdout, end="", flush=True)
        # Clang's analyzer can emit a warning and still return zero with -Werror.
        if result.returncode or re.search(r"\b(?:warning|error):", result.stdout):
            failures += 1
    return failures


def gcov_data(root: Path, units: dict[str, dict], build: Path) -> dict:
    data = {}
    for name in SOURCES:
        unit = units[name]
        argv = command(unit)
        obj = Path(unit["directory"]) / argv[argv.index("-o") + 1]
        notes = obj.with_suffix(".gcno")
        if not notes.is_file() or not obj.with_suffix(".gcda").is_file():
            raise RuntimeError(f"missing coverage data: {name}")
        raw = json.loads(capture(["gcov", "-b", "-c", "-j", "-t", str(notes)], build))
        entries = []
        for entry in raw["files"]:
            p = (Path(raw["current_working_directory"]) / entry["file"]).resolve()
            if p == root / name:
                entries.append(entry)
        if len(entries) != 1:
            raise RuntimeError(f"ambiguous coverage data: {name}")
        lines = {}
        branches = []
        for line in entries[0]["lines"]:
            n = line["line_number"]
            lines[n] = lines.get(n, 0) + line["count"]
            branches.extend((n, b["count"]) for b in line["branches"])
        data[name] = (sum(c > 0 for c in lines.values()), len(lines),
                      sum(c > 0 for _, c in branches), len(branches))
        print(f"MISSED_LINES {name}: " + ",".join(str(n) for n, c in sorted(lines.items()) if not c))
        print(f"MISSED_ARCS {name}: " + ",".join(str(n) for n, c in branches if not c))
    return data


def llvm_tools(build: Path) -> tuple[str, str]:
    version = capture(["clang", "--version"], build)
    major = re.search(r"clang version (\d+)", version)
    if not major:
        raise RuntimeError("cannot determine clang version")
    tools = []
    for name in ("llvm-profdata", "llvm-cov"):
        tool = shutil.which(f"{name}-{major[1]}") or shutil.which(name)
        if not tool or not re.search(rf"\bversion {major[1]}\.", capture([tool, "--version"], build), re.I):
            raise RuntimeError(f"matching LLVM tool not found: {name}")
        tools.append(tool)
    return tools[0], tools[1]


def llvm_data(root: Path, build: Path, profdata: str, cov: str) -> tuple[dict, dict[str, set[int]]]:
    profiles = sorted(str(p) for p in build.glob("*.profraw"))
    if not profiles:
        raise RuntimeError("missing LLVM raw profiles")
    merged = build / "merged.profdata"
    run([profdata, "merge", "-sparse", *profiles, "-o", str(merged)], build)
    binaries = [str(build / test) for test in TESTS]
    args = [cov, "export", f"-instr-profile={merged}", binaries[0]]
    args.extend(f"-object={p}" for p in binaries[1:])
    raw = json.loads(capture(args, build))
    data = {}
    for item in raw["data"]:
        for entry in item["files"]:
            path = Path(entry["filename"]).resolve()
            if not path.is_relative_to(root):
                continue
            name = path.relative_to(root).as_posix()
            if name not in SOURCES:
                continue
            if name in data:
                raise RuntimeError(f"duplicate LLVM coverage: {name}")
            lines = entry["summary"]["lines"]
            branches = entry["summary"]["branches"]
            data[name] = (lines["covered"], lines["count"],
                          branches["covered"], branches["count"])
    # Use LLVM's own line-count rendering for uncovered source locations.
    missed_by_file: dict[str, set[int]] = {}
    for name in SOURCES:
        show = [cov, "show", f"-instr-profile={merged}", "-show-line-counts",
                "-show-instantiations=false", "-use-color=false", binaries[0]]
        show.extend(f"-object={p}" for p in binaries[1:])
        show.append(str(root / name))
        report = capture(show, build)
        missed = []
        for line in report.splitlines():
            match = re.match(r"^\s*(\d+)\s*\|\s*0\s*\|", line)
            if match:
                missed.append(match[1])
        print(f"LLVM_MISSED_LINES {name}: " + ",".join(missed))
        missed_by_file[name] = {int(n) for n in missed}
    return data, missed_by_file


def summarize(data: dict, compiler: str, crc: int, gap_lines: set[int]) -> bool:
    if set(data) != set(SOURCES) or any(row[1] == 0 for row in data.values()):
        raise RuntimeError("incomplete coverage scope")
    print(f"COVERAGE compiler={compiler} crc={crc} (production .c files only)")
    for name in SOURCES:
        lc, lt, bc, bt = data[name]
        print(f"COVERAGE_FILE {name} lines={lc}/{lt} branches={bc}/{bt}")
    lc, lt, bc, bt = (sum(v[i] for v in data.values()) for i in range(4))
    if not bt:
        raise RuntimeError("branch coverage missing")
    print(f"COVERAGE_TOTAL lines={lc}/{lt} ({100 * lc / lt:.2f}%) "
          f"branches={bc}/{bt} ({100 * bc / bt:.2f}%)")
    print("COVERAGE_TARGET " + ("MET" if meets_gate(lc, lt, bc, bt) else "NOT_MET (raw)"))
    if compiler == "clang":
        print(f"LLVM_NONEXECUTABLE_GAP_LINES {PDU}: "
              + ",".join(str(n) for n in sorted(gap_lines)))
        adjusted = lt - len(gap_lines)
        print(f"LLVM_EXECUTABLE_LINE_COVERAGE lines={lc}/{adjusted} "
              f"({100 * lc / adjusted:.2f}%)")
    passed = meets_gate(lc, lt, bc, bt, len(gap_lines))
    print("COVERAGE_GATE " + ("PASS" if passed else "FAIL"))
    return passed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", choices=("gcc", "clang"))
    parser.add_argument("crc", type=int, choices=(0, 1, 2))
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="embmodbus-analysis-") as temporary:
        build = Path(temporary)
        compiler = args.compiler
        run([compiler, "--version"], root)
        if compiler == "gcc":
            run(["gcov", "--version"], root)
            flags = "--coverage -O0"
        else:
            profdata, cov = llvm_tools(build)
            flags = "-fprofile-instr-generate -fcoverage-mapping -O0"
        run(["cmake", "-S", str(root), "-B", str(build),
             f"-DCMAKE_C_COMPILER={compiler}", "-DCMAKE_BUILD_TYPE=Debug",
             "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", f"-DCMAKE_C_FLAGS={flags}",
             "-DBUILD_TESTING=ON", "-DEMBMODBUS_SANITIZE=OFF",
             "-DEMBMODBUS_BUILD_RTU_PORT=ON", "-DEMBMODBUS_BUILD_TCP_PORT=ON",
             "-DEMBMODBUS_REQUIRE_TCP_FAULT_TEST=ON",
             f"-DEMBMODBUS_CRC_MODE={args.crc}"], root)
        run(["cmake", "--build", str(build), "--parallel", "2"], root)
        if any(not (build / test).is_file() for test in TESTS):
            raise RuntimeError("expected test executable missing")
        units = compile_units(root, build)
        env = dict(os.environ, LLVM_PROFILE_FILE=str(build / "%p-%m.profraw"))
        run(["ctest", "--test-dir", str(build), "--output-on-failure",
             "--timeout", "30", "--no-tests=error"], root, env=env)
        gap_lines: set[int] = set()
        if compiler == "gcc":
            data = gcov_data(root, units, build)
        else:
            data, missed = llvm_data(root, build, profdata, cov)
            gap_lines = llvm_gap_lines(root, data, missed)
        coverage_passed = summarize(data, compiler, args.crc, gap_lines)
        failures = analyze(units, compiler, build)
        print(f"ANALYZER_TOTAL translation_units={len(units)} findings_or_errors={failures}")
        return int(failures != 0 or not coverage_passed)


if __name__ == "__main__":
    raise SystemExit(main())
