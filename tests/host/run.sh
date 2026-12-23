#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Host test of the CCM*, MMO hash and keyed hash of src/ss/ss_ccm.c.
# Usage: tests/host/run.sh   (CC overrides the compiler)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
cc=${CC:-cc}
work=$(mktemp -d "${TMPDIR:-/tmp}/zb-ccm.XXXXXX")
trap 'rm -rf "$work"' EXIT

# The stubs stand in for SDK headers. Each prototype they declare must be
# present verbatim in the real header, so a signature change is caught here.
check_stub() {
	stub=$1
	real=$2
	# The SDK headers have CRLF line endings.
	tr -d '\r' < "$real" > "$work/real.h"
	grep -E '^[a-z].*\);$' "$stub" | while IFS= read -r line; do
		if ! grep -Fxq -- "$line" "$work/real.h"; then
			echo "stub line not found in $real: $line" >&2
			exit 1
		fi
	done
}
check_stub "$here/stubs/security_service.h" "$root/src/sdk/zigbee/ss/security_service.h"
check_stub "$here/stubs/drv_security.h" "$root/src/sdk/proj/drivers/drv_security.h"

flags="-std=c99 -pedantic -Wall -Wextra -Wno-unused-parameter -Werror \
-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined \
-fno-sanitize-recover=all -I$here/stubs -I$root/src/ss"

# shellcheck disable=SC2086
$cc $flags -o "$work/test_ccm" \
	"$root/src/ss/ss_ccm.c" "$here/test_ccm.c" "$here/aes128.c"
"$work/test_ccm"
