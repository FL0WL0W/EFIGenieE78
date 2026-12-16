#!/usr/bin/env bash

set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "Usage: $0 <bootloader.bin> <application.bin> <output.bin>" >&2
    exit 2
fi

bootloader=$1
application=$2
output=$3
boot_offset=$((0x4000))
app_offset=$((0x10000))
app_entry=$((0x80000))
flash_size=$((0x300000))
config_offset=$((0x2e0000))
boot_size=$(stat -c %s "$bootloader")
app_size=$(stat -c %s "$application")
app_end=$((app_offset + app_size))

if (( boot_size < 12 || boot_offset + boot_size > app_offset ||
      app_end <= app_entry || app_end > config_offset )); then
    echo "Bootloader or application image does not fit its flash region" >&2
    exit 1
fi

boot_header=$(od -An -tx1 -N8 "$bootloader" | tr -d ' \n')
app_header=$(od -An -tx1 -N8 "$application" | tr -d ' \n')
if [[ "$boot_header" != 005a000000004008 || "$app_header" != 045a000000080000 ]]; then
    echo "Unexpected bootloader or application RCHW and reset vector" >&2
    exit 1
fi

if [[ "$output" -ef "$bootloader" || "$output" -ef "$application" ]]; then
    echo "Output path must not overwrite an input image" >&2
    exit 1
fi

temp=$(mktemp "${output}.XXXXXX")
trap 'rm -f "$temp"' EXIT
head -c "$flash_size" /dev/zero | tr '\000' '\377' > "$temp"
dd if="$bootloader" of="$temp" bs=1 seek="$boot_offset" conv=notrunc status=none
dd if="$application" of="$temp" bs=1 seek="$app_offset" conv=notrunc status=none
mv -f "$temp" "$output"

printf 'Built %s: bootloader at 0x%X, application at 0x%X, total 0x%X bytes\n' \
    "$output" "$boot_offset" "$app_offset" "$flash_size"
