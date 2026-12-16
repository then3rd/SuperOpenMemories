#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    echo "usage: build.sh NDK_TOOLCHAIN OUTPUT_DIR" >&2
    exit 2
fi

tc=$1
out=$2
src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$out"

cc="$tc/bin/clang"
ld="$tc/bin/ld.lld"
nm="$tc/bin/llvm-nm"
objcopy="$tc/bin/llvm-objcopy"
objdump="$tc/bin/llvm-objdump"

"$cc" --target=armv7a-none-eabi -march=armv7-a -mthumb -mcpu=cortex-a5 \
    -mfloat-abi=soft -mfpu=none -Os -ffreestanding -fno-builtin -fno-pic \
    -fno-stack-protector -fomit-frame-pointer -fno-unwind-tables -fno-asynchronous-unwind-tables \
    -fno-jump-tables -mno-unaligned-access -Wall -Wextra -Werror \
    -c "$src/mods_menu.c" -o "$out/mods_menu.o"
"$ld" --build-id=none -T "$src/payload.ld" "$out/mods_menu.o" -o "$out/payload.elf"
"$objcopy" -O binary --only-section=.text "$out/payload.elf" "$out/payload.bin"
"$nm" -n "$out/payload.elf" > "$out/payload.sym"
"$objdump" -d --triple=thumbv7 "$out/payload.elf" > "$out/payload.dis"
"$tc/bin/llvm-readelf" -r "$out/payload.elf" > "$out/relocations.txt"

if grep -E 'R_ARM_' "$out/relocations.txt" | grep -v 'There are no relocations' >/dev/null; then
    echo "payload contains unresolved relocations" >&2
    exit 1
fi
if grep -E '\b(v[a-z]+\.(f32|f64|i32|32|64)|vpush|vpop|vldr|vstr|vmov)\b' "$out/payload.dis"; then
    echo "VFP/NEON instruction in payload" >&2
    exit 1
fi

sym_offset() {
    awk -v symbol="$1" '$3 == symbol { print $1; found = 1 } END { if (!found) exit 1 }' "$out/payload.sym"
}
payload_size=$(wc -c < "$out/payload.bin" | tr -d ' ')
payload_size_hex=$(printf '%x' "$payload_size")
{
    echo "#ifndef A6000_MODS_MENU_PAYLOAD_OFFSETS_H"
    echo "#define A6000_MODS_MENU_PAYLOAD_OFFSETS_H"
    echo "#define MM_PAYLOAD_SIZE 0x${payload_size_hex}u"
    echo "#define MM_CONTEXT_PTR_OFF 0x$(sym_offset mm_context_ptr)u"
    echo "#define MM_GET_VALUE_OFF 0x$(sym_offset mm_get_value)u"
    echo "#define MM_IS_GRAY_OFF 0x$(sym_offset mm_is_gray)u"
    echo "#define MM_IS_VALUE_GRAY_OFF 0x$(sym_offset mm_is_value_gray)u"
    echo "#define MM_IS_INVALID_OFF 0x$(sym_offset mm_is_invalid)u"
    echo "#define MM_SET_VALUE_OFF 0x$(sym_offset mm_set_value)u"
    echo "#endif"
} > "$out/payload_offsets.h"

echo "payload $payload_size bytes; relocations resolved"
