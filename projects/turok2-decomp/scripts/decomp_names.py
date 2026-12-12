import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
REF = ROOT / "tools" / "turok2-decomp-ref"
NAMES_FILE = REF / "versions" / "symbols_names.us.txt"
LINE_RE = re.compile(r"^\s*(\w+)\s*=\s*0x([0-9A-Fa-f]+);\s*(?://\s*(.*))?")
FUNC_RE = re.compile(r"func_([0-9A-F]{8})")


def load_names(path=NAMES_FILE):
    names = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        match = LINE_RE.match(line)
        if match:
            names[int(match.group(2), 16)] = (match.group(1), match.group(3) or "")
    return names


def find_source(name):
    src = REF / "src"
    pattern = re.compile(rf"^[A-Za-z_][^;\n]*\b{re.escape(name)}\s*\([^;]*$", re.MULTILINE)
    for path in src.rglob("*.c"):
        if pattern.search(path.read_text(encoding="utf-8", errors="ignore")):
            return path.relative_to(REF).as_posix()
    return ""


def scan_used(paths):
    used = set()
    for base in paths:
        files = [base] if base.is_file() else base.rglob("*")
        for path in files:
            if path.suffix in {".c", ".cpp", ".h", ".toml"}:
                used.update(FUNC_RE.findall(path.read_text(encoding="utf-8", errors="ignore")))
    return sorted(int(addr, 16) for addr in used)


def main():
    parser = argparse.ArgumentParser(description="Map func_XXXXXXXX addresses to mgrz18/turok2-decomp names")
    parser.add_argument("targets", nargs="*", help="addresses (0x... or func_...) to look up")
    parser.add_argument("--scan", nargs="*", type=Path, help="scan files/dirs for func_ references")
    parser.add_argument("--markdown", action="store_true", help="emit a markdown table with source files")
    args = parser.parse_args()

    if not NAMES_FILE.exists():
        sys.exit(f"missing {NAMES_FILE}; clone https://github.com/mgrz18/turok2-decomp there")
    names = load_names()

    if args.scan is not None:
        addrs = scan_used(args.scan or [Path(__file__).resolve().parents[1] / "src", Path(__file__).resolve().parents[1] / "turok2.us.toml"])
    else:
        addrs = [int(t.replace("func_", "0x"), 16) for t in args.targets]

    if args.markdown:
        print("| Address | Decomp name | Source |\n|---|---|---|")
    for addr in addrs:
        name, _ = names.get(addr, ("", ""))
        if args.markdown:
            print(f"| func_{addr:08X} | {name or '?'} | {find_source(name) if name else ''} |")
        else:
            print(f"func_{addr:08X}  {name or '?'}")


if __name__ == "__main__":
    main()
