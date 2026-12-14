"""Check the helper's byte patterns against game exes on disk, the way Scan::UniqueInText does in the game: each must
match exactly once in .text. Reads the exes only (no game process).

usage: python tools/check_builds.py <label>=<path to ff7rebirth_.exe> [...]
Patterns are read from native/src/*.hpp (every `constexpr const char* kPat...`/`...Pattern =` string), so the check
follows the source. Exit 1 if any pattern is missing or ambiguous on any exe.
"""
import re
import struct
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "native" / "src"


def patterns():
    out = {}
    for f in sorted(SRC.glob("*.hpp")):
        text = f.read_text(encoding="utf-8")
        for m in re.finditer(r'constexpr const char\*\s+(\w*Pat\w*|\w*Pattern)\s*=\s*((?:"[^"]*"\s*)+);', text):
            out[f"{f.stem}.{m.group(1)}"] = "".join(re.findall(r'"([^"]*)"', m.group(2)))
    return out


def to_regex(pattern):
    parts = []
    for tok in pattern.split():
        parts.append(b"." if tok.startswith("?") else re.escape(bytes([int(tok, 16)])))
    return re.compile(b"".join(parts), re.S)


def text_section(path):
    data = Path(path).read_bytes()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    opt = struct.unpack_from("<H", data, pe + 20)[0]
    sec = pe + 24 + opt
    for i in range(nsec):
        name, vsize, va, rawsize, rawptr = struct.unpack_from("<8sIIII", data, sec + i * 40)
        if name.rstrip(b"\0") == b".text":
            return data[rawptr:rawptr + min(vsize, rawsize)], va
    raise SystemExit(f"{path}: no .text")


def main():
    exes = dict(a.split("=", 1) for a in sys.argv[1:])
    pats = patterns()
    bad = 0
    print("pattern".ljust(34) + "".join(k.rjust(12) for k in exes))
    hits = {}
    for label, path in exes.items():
        text, va = text_section(path)
        for name, p in pats.items():
            ms = [m.start() for m in to_regex(p).finditer(text)]
            hits[(name, label)] = (len(ms), va + ms[0] if len(ms) == 1 else None)
    for name in pats:
        row = name.ljust(34)
        for label in exes:
            n, rva = hits[(name, label)]
            row += (f"1 {rva:#x}" if n == 1 else f"{n} BAD").rjust(12)
            bad += n != 1
        print(row)
    print("all unique" if not bad else f"{bad} missing or ambiguous")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
