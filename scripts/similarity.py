#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Token similarity between this tree and another one, as percentages only.

Identifiers and literals are normalised, so renaming does not hide a copy.
No text of the other tree is printed.  Usage: similarity.py <other-src-dir>
"""
import pathlib
import re
import sys

N = 25
LEX = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|[A-Za-z_]\w*|\d\w*|->|<<|>>|[=!<>&|+-]=|&&|\|\||\+\+|--|\S')
KEYWORDS = set("if else for while do switch case default break continue return goto "
               "sizeof static const struct union enum typedef void extern".split())


def grams(path, keep_names):
    text = path.read_text(errors="replace")
    text = re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)
    text = re.sub(r"^\s*#.*$", " ", text, flags=re.M)
    out = []
    for t in LEX.findall(text):
        if not keep_names:
            if re.match(r"[A-Za-z_]", t) and t not in KEYWORDS:
                t = "I"
            elif re.match(r"[\d\"']", t):
                t = "L"
        out.append(t)
    return [tuple(out[i:i + N]) for i in range(max(0, len(out) - N + 1))]


def main():
    here = pathlib.Path(__file__).resolve().parent.parent / "src"
    other = pathlib.Path(sys.argv[1])
    files = [p for p in other.rglob("*.c") if "sdk" not in p.relative_to(other).parts]
    refs = {k: {g for p in files for g in grams(p, k)} for k in (False, True)}
    print("%-34s %10s %8s" % ("file", "structure", "exact"))
    for p in sorted(here.rglob("*.c")):
        if "sdk" in p.relative_to(here).parts:
            continue
        row = []
        for keep in (False, True):
            g = grams(p, keep)
            row.append(100.0 * sum(x in refs[keep] for x in g) / len(g) if g else 0.0)
        print("%-34s %9.1f%% %7.1f%%" % (p.relative_to(here), *row))


if __name__ == "__main__":
    main()
