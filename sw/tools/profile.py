#!/usr/bin/env python3
"""Mirage 2000: a profiling Kickstart's report as function names (sw/tools/profile.py).

  profile.py LOG core-prof.elf [NM [AROS]]      the last report in a serial recording

With lines "[map] module section from to" in the recording (sw/boardtests/sizewatch.c prints them) and
the folder AROS (the build's AROS files), code loaded from disk gets its names too.

core-prof.elf (AROS: arch/riscv-mirage2000/kernel/kernel_profile.c) samples where the CPU is
1000 times a second and sends its counts on the serial port once the machine goes quiet.
"""
import bisect
import collections
import re
import subprocess
import sys


def main() -> int:
    log, elf = sys.argv[1:3]
    nm = sys.argv[3] if len(sys.argv) > 3 else "riscv-none-elf-nm"
    syms = []
    mod = "?"
    for line in subprocess.run([nm, "-n", elf], capture_output=True, text=True, check=True).stdout.splitlines():
        f = line.split()
        if len(f) == 3 and f[1] in "tTwW" and not f[2].startswith((".L", "$")):
            syms.append((int(f[0], 16), f[2]))
    # the modules loaded from disk
    text = open(log, errors="replace").read()
    mods = []
    if len(sys.argv) > 4:
        import os
        files = {}
        for d, _, fs in os.walk(sys.argv[4]):
            for f in fs:
                if "Developer" not in d:
                    files.setdefault(f.lower(), os.path.join(d, f))
        for m, a, b in sorted(set(re.findall(r"\[map\] (.+?) \.text\S* ([0-9a-f]+) ([0-9a-f]+)", text))):
            own = []
            if m.lower() in files:
                for line in subprocess.run([nm, "-n", files[m.lower()]], capture_output=True, text=True).stdout.splitlines():
                    f = line.split()
                    if len(f) == 3 and f[1] in "tTwW" and not f[2].startswith((".L", "$")):
                        own.append((int(f[0], 16), f[2]))
            mods.append((int(a, 16), int(b, 16), m, [x for x, _ in own], own))
    addrs = [a for a, _ in syms]
    end = addrs[-1] + 4096

    def name(a: int) -> str:
        for lo, hi, m, at, own in mods:
            if lo <= a <= hi:
                i = bisect.bisect_right(at, a - lo) - 1
                return m + ": " + (own[i][1] if i >= 0 else "?")
        if not addrs or a < addrs[0] or a > end:
            return "(loaded from disk)" if a < 0x08000000 else "(elsewhere)"
        return syms[bisect.bisect_right(addrs, a) - 1][1]

    reports = re.findall(r"\[prof\] begin (.*?)\[prof\] end", text, re.S)
    if not reports:
        print("no complete report in", log)
        return 1
    r = reports[-1]
    head = r.splitlines()[0]
    v = {k: int(n) for k, n in re.findall(r"(\w+)=(\d+)", head)}
    fn, calls = collections.Counter(), collections.defaultdict(collections.Counter)
    for pc, ra, n in re.findall(r"@(?:0x)?([0-9a-fA-F]+) (?:0x)?([0-9a-fA-F]+) (\d+)", r):
        f = name(int(pc, 16) | 8)
        fn[f] += int(n)
        calls[f][name(int(ra, 16) - 2)] += int(n)
    total = sum(fn.values()) or 1
    print(f"{len(reports)} report(s); the last: {v['busy']} busy samples (ms), {v['idle']} idle, {v['lost']} lost; "
          f"{v['kinstrs'] / max(v['kcycles'], 1):.2f} instructions a cycle")
    for n, t in re.findall(r"\[prof\] task (\d+) (.*)", r):
        print(f"  {100 * int(n) / v['busy']:5.1f} %  task {t.strip()}")
    print()
    for f, n in fn.most_common(40):
        by = ", ".join(f"{c} {100 * k // n} %" for c, k in calls[f].most_common(3) if c != f)
        print(f"  {100 * n / total:5.1f} %  {f:<44} from {by}")
    return 0


sys.exit(main())
