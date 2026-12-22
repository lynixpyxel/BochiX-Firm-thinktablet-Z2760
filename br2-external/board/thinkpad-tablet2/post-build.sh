#!/bin/sh
set -eu

BOARD_DIR="$(dirname "$0")"

if [ ! -d "$BINARIES_DIR/efi-part/EFI/BOOT" ]; then
	echo "ERROR: $BINARIES_DIR/efi-part/EFI/BOOT missing (is BR2_TARGET_GRUB2_I386_EFI enabled?)" >&2
	exit 1
fi

cp -f "$BOARD_DIR/grub-efi.cfg" "$BINARIES_DIR/efi-part/EFI/BOOT/grub.cfg"
