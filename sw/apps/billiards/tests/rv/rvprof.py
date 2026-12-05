#!/usr/bin/env python3
"""Zeitlos billiards -- instructions per function, from rvhost's RVPROF file.

    RVPROF=/tmp/prof.txt rvhost rvbench.bin
    rvprof.py rvbench.elf /tmp/prof.txt
"""
import subprocess, sys, bisect

syms = []
for line in subprocess.run(["nm", "-n", sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    parts = line.split()
    if len(parts) == 3 and parts[1].lower() == "t" and not parts[2].startswith(".L"):
        syms.append((int(parts[0], 16), parts[2]))
addrs = [a for a, _ in syms]
total, per = 0, {}
for line in open(sys.argv[2]):
    a, n = line.split()
    a, n = int(a, 16), int(n)
    i = bisect.bisect_right(addrs, a) - 1
    name = syms[i][1] if i >= 0 else "?"
    per[name] = per.get(name, 0) + n
    total += n
for name, n in sorted(per.items(), key=lambda x: -x[1])[:20]:
    print(f"{100.0 * n / total:6.2f}%  {n:12d}  {name}")
