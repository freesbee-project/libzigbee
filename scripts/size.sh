#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Size of the router sample built with libzigbee (docs/spec/size-optimization.md).
# Usage: scripts/size.sh <toolchain> <sdk> <out>
# Fails if the image or .bss grows beyond the limits below; lower them with each
# gain.
set -eu

IMAGE_LIMIT=191544 # bytes of sampleLight-new.bin
BSS_LIMIT=26396    # bytes of .bss of its ELF
RAMCODE_LIMIT=5808 # bytes of .ram_code, which occupies SRAM too

tc=$1
sdk=$2
out=$3
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd)

cmake -S "$root" -B "$out/lib" -DTOOLCHAIN_PREFIX="$tc" >"$out/cmake.log" 2>&1
cmake --build "$out/lib" -j8 --target zb_router >"$out/lib.log" 2>&1
make -j8 -f "$root/tests/sdk_apps/Makefile" SDK="$sdk" TC32="$tc" LIBS="$out/lib" \
	NAME=new OUT="$out/img" "$out/img/sampleLight-new.bin" >"$out/img.log" 2>&1

python3 - "$tc" "$out" "$root" "$IMAGE_LIMIT" "$BSS_LIMIT" "$RAMCODE_LIMIT" <<'EOF'
import collections, pathlib, subprocess, sys

tc, out, root = sys.argv[1], pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
image_limit, bss_limit, ramcode_limit = map(int, sys.argv[4:7])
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
owner = {}
for name, size, _, obj in symbols(run("nm", "-S", out / "lib/libzb_router.a")):
    owner[name, size] = module_of.get(obj, obj)

elf = out / "img/sampleLight-new.elf"
image = (out / "img/sampleLight-new.bin").stat().st_size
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

sections = run("size", "-A", elf)
bss = sum(int(p[1]) for p in map(str.split, sections.splitlines())
          if len(p) >= 2 and p[0] == ".bss")
ramcode = sum(int(p[1]) for p in map(str.split, sections.splitlines())
              if len(p) >= 2 and p[0] == ".ram_code")

print(f"image {image} bytes, {NV - image} below NV; .bss {bss}; .ram_code {ramcode}")
print(run("size", elf), end="")
print("\nmodule      flash    ram")
for m in sorted(flash | ram, key=lambda m: -flash[m]):
    print(f"{m:8} {flash[m]:8} {ram[m]:6}")
print(f"{'stack':8} {sum(flash.values()):8} {sum(ram.values()):6}")
for title, kinds, count in (("functions", "tT", 30), (".bss objects", "bB", 10)):
    print(f"\nlargest {title}")
    for name, size, _, _ in sorted((s for s in linked if s[2] in kinds),
                                   key=lambda s: -s[1])[:count]:
        print(f"{size:6} {owner.get((name, size), '-'):6} {name}")

if image > image_limit or bss > bss_limit or ramcode > ramcode_limit:
    sys.exit(f"size.sh: over the limit (image {image_limit}, .bss {bss_limit}, "
             f".ram_code {ramcode_limit})")
EOF
