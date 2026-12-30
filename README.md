# libzigbee

A clean-room implementation of the Zigbee stack libraries that the open Telink
Zigbee SDK links against: MAC, NWK, APS, security, ZDO, BDB base and Green Power
stubs. The output is three archives: `libzb_ed.a`, `libzb_router.a` and
`libzb_coordinator.a`.

Status: all modules are written from the audited specifications (`docs/spec/`).
Joining and first application data work in the emulator, also with vendor peers.

## Build

    cmake -S . -B build -DTOOLCHAIN_PREFIX=<tc32 toolchain>
    cmake --build build -j

`-DZB_ABI_FLAGS=OFF` builds without `-fpack-struct`, `-fshort-enums` and
`-fshort-wchar`. Everything linked with the library must agree; for the SDK
samples pass `ABI=` to their Makefile.

`-DZB_CHIP=826x` builds for the TLSR8269 (32 KB of SRAM) instead of the
TLSR8258; pass `CHIP=826x` to the Makefile of the SDK samples.
`scripts/size.sh` builds both and checks the free RAM of the 826x images.

The master keys of distributed and touchlink joining are not part of the
repository. Give them to the build as 32 hex digits each:

    cmake -S . -B build -DTOOLCHAIN_PREFIX=<tc32 toolchain> \
        -DSS_LINKKEY_DISTRIBUTED_MASTER=<key> -DSS_TOUCHLINK_KEY_MASTER=<key>

Without the first a device cannot join a distributed network with that key,
without the second there is no touchlink.

The `libraries` workflow builds the three TLSR8258 archives with the
[TC32 toolchain](https://github.com/devbis/tc32) and publishes them as the
`tc32_gcc` artifact.

## Test

    scripts/check_exports.sh <toolchain>/bin/tc32-elf-nm build

    # Single modules on the host, built with the SDK headers
    tests/host/unit.py

    # The CMake options of the master keys, with random values
    scripts/check_key_options.py <toolchain>

    # 64-bit pointers and 16-bit int: syntax and types only (needs clang)
    scripts/check_widths.sh

    # Link the SDK samples with the archives, then run them in mcuemu
    make -j8 -f tests/sdk_apps/Makefile SDK=<tl_zigbee_sdk> TC32=<toolchain> \
        LIBS=$PWD/build NAME=new OUT=<dir>
    tests/emulator/run.py --emulator <mcuemu> --images <dir> --out <dir>/emu \
        --pair new:new

Build the samples a second time with `LIBS=<sdk>/zigbee/lib/tc32 NAME=vendor`
to run mixed networks (`--pair new:vendor --pair vendor:new`). `run.py` needs
`tshark`.

See `AGENTS.md` for the clean-room rules.
