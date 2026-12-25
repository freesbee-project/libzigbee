#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Size of the router, coordinator and two end device samples built with
# libzigbee.
# Usage: scripts/size.sh <toolchain> <sdk> <out>
# Fails if an image or its .bss grows beyond the limits below, or if a TLSR8269
# (826x, 32 KB of SRAM) image leaves less free RAM; tighten the limits with
# each gain.
set -eu

# Per sample: bytes of the .bin, of .bss of its ELF and of .ram_code, which
# occupies SRAM too.
LIMITS="
sampleLight:router:187992:23452:5808
sampleSwitch:ed:140348:13124:5540
sampleContactSensor:ed:126924:13188:5540
sampleGW:coordinator:169008:27628:5840
"

# TLSR8269: least bytes from _end_bss_ to the end of SRAM, where the stack of
# the main loop grows down from 0x810000.  It goes about 1000 bytes deep in the
# router and 1150 in the coordinator, measured in the emulator, so the
# coordinator does not run at its present figure.  Wanted: 4000 for the router,
# 2900 for the coordinator.
FREE_826X="
sampleLight:2326
sampleSwitch:7318
sampleContactSensor:7302
sampleGW:330
"

tc=$1
sdk=$2
out=$3
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)

# build <chip> <directory>
build() {
	mkdir -p "$2"
	cmake -S "$root" -B "$2/lib" -DTOOLCHAIN_PREFIX="$tc" -DZB_CHIP="$1" \
		>"$2/cmake.log" 2>&1
	cmake --build "$2/lib" -j8 --target zb_router zb_ed zb_coordinator \
		>"$2/lib.log" 2>&1
	make -j8 -f "$root/tests/sdk_apps/Makefile" SDK="$sdk" TC32="$tc" \
		LIBS="$2/lib" CHIP="$1" NAME=new OUT="$2/img" \
		"$2/img/sampleLight-new.bin" "$2/img/sampleSwitch-new.bin" \
		"$2/img/sampleContactSensor-new.bin" "$2/img/sampleGW-new.bin" \
		>"$2/img.log" 2>&1
}

build 8258 "$out"
build 826x "$out/826x"

python3 - "$tc" "$out" "$root" $LIMITS $FREE_826X <<'EOF'
import collections, pathlib, subprocess, sys

tc, out, root = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
NV = 212992

def run(tool, *args):
    return subprocess.run([f"{tc}/bin/tc32-elf-{tool}", *map(str, args)],
                          capture_output=True, text=True, check=True).stdout

def symbols(text):
    """(name, size, type) of nm -S output, with the object file it is listed under."""
    obj = None
    for line in text.splitlines():
        p = line.split()
        if len(p) == 1 and line.endswith(":"):
            obj = line[:-1]
        elif len(p) == 4:
            yield p[3], int(p[1], 16), p[2], obj

module_of = {f.name + ".obj": f.parent.name for f in (root / "src").glob("*/*.c")}

def report(app, role, image_limit, bss_limit, ramcode_limit):
    owner = {}
    lib = out / f"lib/libzb_{role}.a"
    for name, size, _, obj in symbols(run("nm", "-S", lib)):
        owner[name, size] = module_of.get(obj, obj)

    elf = out / f"img/{app}-new.elf"
    image = (out / f"img/{app}-new.bin").stat().st_size
    linked = list(symbols(run("nm", "-S", elf)))
    flash, ram = collections.Counter(), collections.Counter()
    for name, size, kind, _ in linked:
        module = owner.get((name, size))
        if module is None:
            continue
        if kind in "tTrRdD":
            flash[module] += size
        if kind in "bBdD":
            ram[module] += size

    sections = [l.split() for l in run("size", "-A", elf).splitlines()]
    bss = sum(int(p[1]) for p in sections if len(p) >= 2 and p[0] == ".bss")
    ramcode = sum(int(p[1]) for p in sections if len(p) >= 2 and p[0] == ".ram_code")

    print(f"{app}: image {image} bytes, {NV - image} below NV; .bss {bss}; "
          f".ram_code {ramcode}")
    print(run("size", elf), end="")
    print("\nmodule      flash    ram")
    for m in sorted(flash | ram, key=lambda m: (-flash[m], m)):
        print(f"{m:8} {flash[m]:8} {ram[m]:6}")
    print(f"{'stack':8} {sum(flash.values()):8} {sum(ram.values()):6}")
    for title, kinds, count in (("functions", "tT", 30), (".bss objects", "bB", 10)):
        print(f"\nlargest {title}")
        for name, size, _, _ in sorted((s for s in linked if s[2] in kinds),
                                       key=lambda s: -s[1])[:count]:
            print(f"{size:6} {owner.get((name, size), '-'):6} {name}")
    print()
    if image > image_limit or bss > bss_limit or ramcode > ramcode_limit:
        return (f"{app} over the limit (image {image_limit}, .bss {bss_limit}, "
                f".ram_code {ramcode_limit})")
    return None

def free_826x(app, least):
    elf = out / f"826x/img/{app}-new.elf"
    end = next(int(p[0], 16) for p in (l.split() for l in run("nm", elf).splitlines())
               if p[-1] == "_end_bss_")
    free = 0x810000 - end
    print(f"826x {app}: free RAM {free}")
    if free < least:
        return f"826x {app} has less than {least} bytes of free RAM"
    return None

over = []
for spec in sys.argv[4:]:
    app, *fields = spec.split(":")
    if len(fields) == 1:
        over.append(free_826x(app, int(fields[0])))
    else:
        over.append(report(app, fields[0], *map(int, fields[1:])))
if any(over):
    sys.exit("size.sh: " + "; ".join(filter(None, over)))
EOF
