#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""PreToolUse hook: keep reconstructed sources away from implementers.

It refuses a tool call that names a contaminated path or disassembles an
archive.  It is a guard against mistakes, not a sandbox.  Paths are compared
as text, so a call that builds a path piecemeal is not caught.
"""
import json
import re
import sys

FORBIDDEN = [
    (r"zephyr-zigbee", "the Zephyr port, whose stack core was imported from the reconstruction"),
    (r"\.\./zephyr-iot-drivers", "possible copies of the reconstruction"),
    (r"docs/spec/(?:port-notes|audit-)", "notes that are not for implementers"),
    (r"objdump|tc32-elf-gdb|tcdb", "disassembly"),
]
# Patterns of one machine, not committed: one "pattern<TAB>reason" per line.
try:
    with open(__file__.replace("guard.py", "guard.local")) as f:
        FORBIDDEN += [tuple(l.rstrip("\n").split("\t", 1)) for l in f if "\t" in l]
except FileNotFoundError:
    pass


def main():
    call = json.load(sys.stdin)
    text = json.dumps(call.get("tool_input", {}), ensure_ascii=False)
    tool = call.get("tool_name", "")
    if tool in ("Write", "Edit"):
        text = str(call.get("tool_input", {}).get("file_path", ""))
    for pattern, what in FORBIDDEN:
        if re.search(pattern, text):
            print("Clean room: this names %s (pattern %s). Implementers work from docs/spec, "
                  "src/sdk, the open SDK and public standards. Report gaps to the "
                  "maintainer." % (what, pattern), file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
