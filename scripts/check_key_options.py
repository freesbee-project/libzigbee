#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The master keys reach the library through CMake options.

Usage: scripts/check_key_options.py <toolchain>

The repository holds no key values, so random ones are used: the library built
with an option must contain its value, and a value of a wrong length must stop
the configuration.
"""
import pathlib
import secrets
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
OPTIONS = ("SS_LINKKEY_DISTRIBUTED_MASTER", "SS_TOUCHLINK_KEY_MASTER")


def cmake(build, *defs):
    return subprocess.run(["cmake", "-S", str(ROOT), "-B", build,
                           "-DTOOLCHAIN_PREFIX=" + sys.argv[1], *defs],
                          capture_output=True, text=True)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    values = {name: secrets.token_bytes(16) for name in OPTIONS}
    bad = []
    with tempfile.TemporaryDirectory() as build:
        defs = ["-D%s=%s" % (n, v.hex()) for n, v in values.items()]
        if cmake(build, *defs).returncode != 0 or subprocess.run(
                ["cmake", "--build", build, "--target", "zb_router", "-j8"],
                capture_output=True).returncode != 0:
            sys.exit("check_key_options: the build failed")
        lib = (pathlib.Path(build) / "libzb_router.a").read_bytes()
        bad += ["%s is not in the library" % n for n, v in values.items() if v not in lib]
    with tempfile.TemporaryDirectory() as build:
        for name in OPTIONS:
            if cmake(build, "-D%s=%s" % (name, secrets.token_hex(15))).returncode == 0:
                bad.append("%s accepts 15 octets" % name)
            cmake(build, "-U" + name)
    for line in bad:
        print("check_key_options: " + line)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
