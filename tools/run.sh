#!/bin/bash
# SPDX-License-Identifier: MIT
# Boot a Lyra branch with a window and user-mode networking.
#   tools/run.sh            # latest
#   tools/run.sh stable
set -e
cd "$(dirname "$0")/.."
VARIANT=${1:-${VARIANT:-$(make -s --no-print-directory print-VARIANT)}}
ISO="lyra-$VARIANT.iso"
[ -f "$ISO" ] || make VARIANT="$VARIANT" iso
exec qemu-system-x86_64 -cdrom "$ISO" -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0 "$@"
