#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Stack high-water of the SDK samples in mcuemu.

  stack_depth.py <mcuemu> <toolchain> <images>

<images> holds the 8258 images of tests/sdk_apps with their ELF files, built
with NAME=new and NAME=new-probe.  cstartup_8258.S fills the SRAM above .bss
with 0xFF, the IRQ stack is part of .bss and starts zeroed: the lowest word
that lost its fill is the deepest the stack went.  "mcuemu network" models the
8258 only; the code of the stack is the same for the 8269.
"""
import concurrent.futures as cf, pathlib, subprocess, sys
emu, tc, img = sys.argv[1], sys.argv[2] + "/bin", pathlib.Path(sys.argv[3])
apps = {"c": "sampleGW", "r": "sampleLight", "s": "sampleSwitch", "k": "sampleContactSensor"}
runs = {
    "join-all": [("c", "new", "0s"), ("r", "new", "7s"), ("s", "new", "20s"), ("k", "new", "30s")],
    "probe-r": [("c", "new", "0s"), ("r", "new-probe", "7s")],
    "probe-s": [("c", "new", "0s"), ("s", "new-probe", "7s")],
    "probe-cr": [("c", "new-probe", "0s"), ("r", "new", "7s")],
}

def syms(app, build):
    out = subprocess.run([tc + "/tc32-elf-nm", "-S", img / f"{app}-{build}.elf"],
                         capture_output=True, text=True, check=True).stdout
    return {p[-1]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) >= 3}

def run(name, nodes):
    cmd = [emu, "network", "--model", "TLSR8258F512", "--steps", "2000000000"]
    for n, build, start in nodes:
        cmd += ["--node", f"{n}={img}/{apps[n]}-{build}.bin", "--dump-sram", f"{n}=0x840000:65536"]
        if start != "0s":
            cmd += ["--start-at", f"{n}={start}"]
    out = subprocess.run(cmd, capture_output=True, text=True).stdout
    res = []
    frames = out.count(" zigbee-802.15.4 ")
    for line in out.splitlines():
        if not (line.startswith("node ") and " SRAM 0x840000 =" in line):
            continue
        n = line.split()[1]
        build = dict((a, b) for a, b, _ in nodes)[n]
        mem = bytes.fromhex(line.split("=", 1)[1].replace(" ", ""))
        s = syms(apps[n], build)
        def low(a, b, paint=b"\0\0\0\0"):
            return next((i for i in range(a, b, 4) if mem[i - 0x840000:i - 0x840000 + 4] != paint), b)
        end = (s["_end_bss_"] + 3) & ~3
        svc = 0x850000 - low(end, 0x850000, b"\xff" * 4)
        irq = s["irq_stk"] + 512 - low(s["irq_stk"], s["irq_stk"] + 512)
        res.append(f"{name:9} {apps[n]:20} svc {svc:5} irq {irq:4}  frames {frames}")
    return res

with cf.ThreadPoolExecutor(4) as pool:
    for r in pool.map(lambda kv: run(*kv), runs.items()):
        print("\n".join(r))
