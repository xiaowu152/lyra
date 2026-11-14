#!/bin/bash
# Boot the record branch.  It is a raw disk image, not an ISO, and it is
# 32-bit, so it runs under qemu-system-i386.
#
#   BOOT=raw    the hand-written loader: the image is a floppy, boot it as one
#   BOOT=grub   the development image: a partitioned disk with GRUB on it
set -e
cd "$(dirname "$0")/.."
IMG=${IMG:-lweios-record.img}
BOOT=${BOOT:-raw}
[ -f "$IMG" ] || BOOT="$BOOT" bash tools/build-record.sh

if [ "$BOOT" = grub ]; then
    DRIVE=(-drive "file=$IMG,format=raw,if=ide")
else
    DRIVE=(-drive "file=$IMG,format=raw,if=floppy,index=0" -boot a)
fi

exec qemu-system-i386 "${DRIVE[@]}" -m 256 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0 "$@"
