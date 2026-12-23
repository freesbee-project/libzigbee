#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Report 16-octet constants in tracked and new files, without printing them.

Published values are allowed by hash in public_keys.txt.  src/sdk is skipped:
it is a verbatim vendor copy.  Exit status 1 when something is reported.
"""
import hashlib
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
RUN = re.compile(r"(?<![0-9A-Za-z])(?:(?:0x)?[0-9A-Fa-f]{2}[\s,:|`-]*){15}(?:0x)?[0-9A-Fa-f]{2}(?![0-9A-Za-z])")


def main():
    allowed = {l.split()[0] for l in (ROOT / "scripts/cleanroom/public_keys.txt").read_text().splitlines()
               if l and l[0] != "#"}
    names = subprocess.check_output(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT, text=True)
    bad = 0
    for name in names.splitlines():
        if name.startswith("src/sdk/"):
            continue
        text = (ROOT / name).read_text(errors="replace")
        for m in RUN.finditer(text):
            value = re.sub(r"[^0-9a-f]", "", m.group().lower().replace("0x", ""))
            if len(set(value)) < 4 or hashlib.sha256(value.encode()).hexdigest() in allowed:
                continue
            print("%s:%d: 16-octet constant, sha256 %s" % (
                name, text.count("\n", 0, m.start()) + 1, hashlib.sha256(value.encode()).hexdigest()))
            bad = 1
    return bad


if __name__ == "__main__":
    sys.exit(main())
