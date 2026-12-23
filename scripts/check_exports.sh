#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# List the symbols of docs/spec/exports-<role>.txt an archive does not define.
# Usage: check_exports.sh <nm> <build-dir>
set -eu
nm=$1; build=$2
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
rc=0
for role in ed router coordinator; do
	"$nm" "$build/libzb_$role.a" | awk '$2 ~ /^[TDBRCVW]$/ {print $3}' | LC_ALL=C sort -u > "$tmp"
	missing=$(awk '{print $1}' "$root/docs/spec/exports-$role.txt" | LC_ALL=C sort -u | LC_ALL=C comm -23 - "$tmp")
	if [ -n "$missing" ]; then
		echo "$role: missing"; echo "$missing" | sed 's/^/  /'; rc=1
	else
		echo "$role: ok"
	fi
done
exit $rc
