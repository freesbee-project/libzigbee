#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Check that the stack compiles where pointers are 64 bits wide and where int
# and pointers are 16 bits wide, with the SDK's ABI flags and without them. Syntax and types only: nothing is linked or run.
#
# usage: scripts/check_widths.sh            (CLANG=<clang with msp430>)
cd "$(dirname "$0")/.." || exit 1
CLANG=${CLANG:-clang}
tmp=$(mktemp -d) || exit 1
trap 'rm -r "$tmp"' EXIT

# No C library of the target is needed: these are all the stack uses.
mkdir "$tmp/libc"
cat > "$tmp/libc/string.h" <<'H'
void *memcpy(void *, const void *, __SIZE_TYPE__);
void *memmove(void *, const void *, __SIZE_TYPE__);
void *memset(void *, int, __SIZE_TYPE__);
int memcmp(const void *, const void *, __SIZE_TYPE__);
__SIZE_TYPE__ strlen(const char *);
H

# The SDK defines u32 as unsigned int, which is 16 bits on a 16-bit target. A
# port supplies its own types; here a temporary copy of the headers does.
cp -R src/sdk "$tmp/sdk16"
sed -e 's/^typedef unsigned int u32;/typedef unsigned long u32;/' \
    -e 's/^typedef signed int s32;/typedef signed long s32;/' \
    -e 's/^typedef u32 size_t;/typedef __SIZE_TYPE__ size_t;/' \
    src/sdk/proj/common/types.h > "$tmp/sdk16/proj/common/types.h"

stack=()
for d in src/*/; do
	[ "$d" = src/sdk/ ] || stack+=(-I"${d%/}")
done

# One role on one target. Prints its result; the diagnostics go to log.<name>.
check()
{
	local bits=$1 triple=$2 sdk=$3 name=$4 ed=$5 router=$6 coord=$7 def=$8
	local inc=(-isystem "$tmp/libc" -isystem "$sdk/apps/sampleContactSensor")
	local d f bad=0

	for d in proj proj/common proj/os proj/drivers platform platform/chip_8258 \
		platform/services/b85m zigbee/common/includes zigbee/aps zigbee/af \
		zigbee/bdb/includes zigbee/gp zigbee/mac/includes zigbee/nwk/includes \
		zigbee/ss zigbee/zcl zigbee/zcl/zll_commissioning zigbee/zdo zigbee/zbapi; do
		inc+=(-isystem "$sdk/$d")
	done
	for f in src/*/*.c; do
		case $f in src/sdk/*) continue ;; esac
		"$CLANG" --target="$triple" -ffreestanding -fsyntax-only -std=gnu99 \
			"${flags[@]}" \
			-Werror=incompatible-function-pointer-types \
			-Werror=int-conversion -Wno-#pragma-messages \
			-DMCU_CORE_8258=1 -DMCU_STARTUP_8258=1 -DNV_ENABLE=1 \
			-DSECURITY_ENABLE=1 -DEND_DEVICE="$ed" -DROUTER="$router" \
			-DCOORDINATOR="$coord" -D"$def"=1 \
			"${stack[@]}" "${inc[@]}" "$f" 2>> "$tmp/log.$bits.$name" || bad=1
	done
	if [ $bad = 0 ]; then
		echo "$bits-bit $abi $name: ok"
	else
		echo "$bits-bit $abi $name: FAILED"
	fi
	return $bad
}

pids=()
for target in "64 x86_64-unknown-linux-elf src/sdk abi" "64 x86_64-unknown-linux-elf src/sdk plain" \
	"16 msp430-elf $tmp/sdk16 abi" "16 msp430-elf $tmp/sdk16 plain"; do
	read -r bits triple sdk abi <<< "$target"
	flags=(-fms-extensions)
	[ "$abi" = plain ] || flags+=(-fpack-struct -fshort-enums -fshort-wchar)
	for role in "ed 1 0 0 ZB_ED_ROLE" "router 0 1 0 ZB_ROUTER_ROLE" \
		"coordinator 0 0 1 ZB_COORDINATOR_ROLE"; do
		read -r name ed router coord def <<< "$role"
		check "$bits" "$triple" "$sdk" "$name" "$ed" "$router" "$coord" "$def" &
		pids+=($!)
	done
done
status=0
for pid in "${pids[@]}"; do
	wait "$pid" || status=1
done
grep -E "(error|warning):" -h "$tmp"/log.* | sed "s#$tmp/##" | sort -u
exit $status
