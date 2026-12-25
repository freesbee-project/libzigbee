#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Host tests of single modules, built with the real SDK headers.

Usage: tests/host/unit.py [name...]        (CC overrides the compiler)

Each tests/host/unit/test_<name>.c starts with a comment naming the sources it
is linked with and the role it is built for:

    /* SOURCES: src/gp/gp_sec.c src/ss/ss_ccm.c
     * ROLE: router */

Every function that neither the test nor its sources define is linked as a stub
that returns 0. Data that they refer to must be defined by the test: a name that
no header declares as a function is reported. The tests
run once with the ABI flags of the SDK and once without them.
"""
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
UNIT = ROOT / "tests" / "host" / "unit"
SDK = ROOT / "src" / "sdk"
CC = os.environ.get("CC", "cc")

SDK_DIRS = """apps/sampleContactSensor proj proj/common proj/os proj/drivers platform
platform/chip_8258 platform/services/b85m zigbee/common/includes zigbee/aps zigbee/af
zigbee/bdb/includes zigbee/gp zigbee/mac/includes zigbee/nwk/includes zigbee/ss zigbee/zcl
zigbee/zcl/zll_commissioning zigbee/zdo zigbee/zbapi""".split()
MODULES = "af aps bdb common gp mac nwk ss zbapi zdo".split()
ROLES = {
    "ed": "-DEND_DEVICE=1 -DZB_ED_ROLE=1",
    "router": "-DROUTER=1 -DZB_ROUTER_ROLE=1",
    "coordinator": "-DCOORDINATOR=1 -DZB_COORDINATOR_ROLE=1",
}
ABIS = {
    "abi": "-fpack-struct -fshort-enums -fshort-wchar",
    "plain": "",
}
# The section attributes of the headers mean nothing on the host.
BASE = """-std=gnu99 -fms-extensions -g -O1 -w -fsanitize=address,undefined
-fno-sanitize-recover=all -Dsection(x)=unused -DMCU_CORE_8258=1 -DMCU_STARTUP_8258=1
-DNV_ENABLE=1 -DSECURITY_ENABLE=1""".split()

HEADERS = []

UNDEFINED = (
    re.compile(r'^\s+"_(\w+)", referenced from', re.M),      # Apple ld
    re.compile(r"undefined reference to [`'](\w+)'"),        # GNU ld
)


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


def is_function(name):
    """A header declares it, directly or behind a macro, with a parameter list."""
    if not HEADERS:
        for h in list((ROOT / "src").rglob("*.h")):
            HEADERS.append(h.read_text(errors="replace"))
    rx = re.compile(r"\b%s\)?\s*\(" % name)
    return any(rx.search(text) for text in HEADERS)


def build(test, abi, work):
    head = test.read_text().split("*/", 1)[0]
    sources = re.search(r"SOURCES:([^\n]*(?:\n \*  [^\n]*)*)", head).group(1)
    sources = [ROOT / s for s in sources.replace("*", " ").split()]
    # Frame access is linked into every test: a stub would read nothing.
    # The pool timers too: a stub would not start them.
    for common in ("zbi_le.c", "zb_timer.c"):
        if ROOT / "src/common" / common not in sources:
            sources.append(ROOT / "src/common" / common)
    role = re.search(r"ROLE:\s*(\w+)", head).group(1)

    flags = BASE + ABIS[abi].split() + ROLES[role].split()
    flags += ["-I" + str(ROOT / "src" / m) for m in MODULES] + ["-I" + str(UNIT)]
    for d in SDK_DIRS:
        flags += ["-isystem", str(SDK / d)]

    flags += ["-include", "tl_common.h"]
    objs = []
    for src in sources + [test]:
        obj = work / (src.stem + ".o")
        r = run([CC, *flags, "-c", str(src), "-o", str(obj)])
        if r.returncode:
            raise RuntimeError(r.stderr)
        objs.append(str(obj))

    exe = work / test.stem
    link = [CC, "-fsanitize=address,undefined", *objs, "-o", str(exe)]
    if sys.platform == "darwin":
        link.append("-Wl,-no_fixup_chains") # packed structures hold pointers
    r = run(link)
    if r.returncode:
        missing = sorted({m for rx in UNDEFINED for m in rx.findall(r.stderr)})
        if not missing:
            raise RuntimeError(r.stderr)
        data = [m for m in missing if not is_function(m)]
        if data:
            raise RuntimeError("the test must define: " + " ".join(data))
        stubs = work / "stubs.c"
        stubs.write_text("".join("long %s(void) { return 0; }\n" % m for m in missing))
        obj = work / "stubs.o"
        run([CC, "-w", "-fno-builtin", "-c", str(stubs), "-o", str(obj)])
        r = run(link + [str(obj)])
        if r.returncode:
            raise RuntimeError(r.stderr)
    return exe


def main(names):
    tests = sorted(UNIT.glob("test_*.c"))
    if names:
        tests = [t for t in tests if t.stem[5:] in names]
    failed = 0
    for test in tests:
        for abi in ABIS:
            with tempfile.TemporaryDirectory(prefix="zb-unit.") as tmp:
                try:
                    r = run([str(build(test, abi, pathlib.Path(tmp)))])
                    ok, log = r.returncode == 0, r.stdout + r.stderr
                except RuntimeError as e:
                    ok, log = False, str(e)
            print("%-5s %s (%s)" % ("ok" if ok else "FAIL", test.stem[5:], abi))
            if not ok:
                failed += 1
                print("\n".join(log.splitlines()[:25]))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
