#!/usr/bin/env python3
"""Checks that every import of a staged Windows package resolves inside the package."""
import os
import re
import subprocess
import sys

OBJDUMP = os.environ.get("OBJDUMP", "x86_64-w64-mingw32-objdump")
EXPORT_ROW = re.compile(r"^\s*\[\s*\d+\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)")
ADDRESS_ROW = re.compile(r"^\s*\[\s*\d+\]\s+\+base\[\s*(\d+)\]")


def parse(path):
    try:
        out = subprocess.run([OBJDUMP, "-p", path], capture_output=True, text=True,
                             errors="replace", check=True).stdout
    except FileNotFoundError:
        sys.exit(f"ERROR: {OBJDUMP} not found")
    imports, exports, ordinals = {}, set(), set()
    cur, mode = None, None
    for line in out.splitlines():
        m = re.match(r"^\s*DLL Name:\s*(\S+)", line)
        if m:
            cur, mode = imports.setdefault(m.group(1).lower(), set()), "imp"
            continue
        if line.startswith("[Ordinal/Name Pointer] Table"):
            cur, mode = None, "exp"
            continue
        if line.startswith("Export Address Table"):
            cur, mode = None, "eat"
            continue
        if mode == "imp" and cur is not None:
            t = line.split()
            if not t:
                cur, mode = None, None
            elif t[0] != "vma:":
                if len(t) >= 4 and t[1] == "<none>":
                    cur.add(t[3])
                elif len(t) >= 2 and t[1].isdigit():
                    cur.add("#" + t[1])
        elif mode == "exp":
            m = EXPORT_ROW.match(line)
            if m:
                ordinals.add(int(m.group(1)))
                exports.add(m.group(2))
        elif mode == "eat":
            m = ADDRESS_ROW.match(line)
            if m:
                ordinals.add(int(m.group(1)))
    return imports, exports, ordinals


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: check-imports.py <package dir> <folder the shipped DLLs come from>...")
    app = sys.argv[1]
    shipped_from = set()
    for d in sys.argv[2:]:
        if os.path.isdir(d):
            shipped_from.update(f.lower() for f in os.listdir(d) if f.lower().endswith(".dll"))
    top = {f.lower(): os.path.join(app, f) for f in os.listdir(app)
           if f.lower().endswith(".dll")}
    pes = sorted(os.path.join(dp, f) for dp, _, fs in os.walk(app) for f in fs
                 if f.lower().endswith((".exe", ".dll")))
    cache = {}

    def info(p):
        if p not in cache:
            cache[p] = parse(p)
        return cache[p]

    problems, used, imports = 0, set(), 0
    for pe in pes:
        rel = os.path.relpath(pe, app)
        table = info(pe)[0]
        if pe.lower().endswith(".exe") and not table:
            print(f"ERROR: no imports read from {rel}")
            problems += 1
        for dll, names in sorted(table.items()):
            imports += len(names)
            if dll in top:
                used.add(dll)
                _, exp, ords = info(top[dll])
                missing = sorted(n for n in names
                                 if (n.startswith("#") and int(n[1:]) not in ords)
                                 or (not n.startswith("#") and n not in exp))
                if missing:
                    problems += len(missing)
                    print(f"MISSING SYMBOL  {rel} -> {dll}: {len(missing)}, e.g. {missing[0]}")
            elif dll in shipped_from:
                problems += 1
                print(f"MISSING DLL     {rel} -> {dll}")
    unused = sorted(set(top) - used)
    print(f"Imports: {imports} in {len(pes)} files checked, {problems} unresolved")
    if unused:
        print("Shipped but imported by nothing: " + ", ".join(unused))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
