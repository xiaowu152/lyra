#!/bin/bash
# SPDX-License-Identifier: MIT
# Fetch the Microsoft-signed shim and the Canonical-signed GRUB that Lyra
# chainloads on UEFI machines.
#
# We do not build shim ourselves: a self-built shim would need the user to
# enrol our certificate into the firmware before the machine would boot it,
# which defeats the point.  Ubuntu's shim carries a Microsoft UEFI CA
# signature, so firmware with Secure Boot on will run it as-is; that shim's
# vendor certificate then accepts Canonical's grubx64.efi.  Lyra's own key
# signs the kernel, which the shim verifies through the db/MOK.
#
# Result: vendor/efi/{BOOTX64.EFI,grubx64.efi,mmx64.efi}, plus SHA256SUMS.
#
# Usage:  tools/fetch-efi.sh
set -e
cd "$(dirname "$0")/.."

command -v apt-get >/dev/null || { echo "needs apt-get (Ubuntu/Debian host)"; exit 1; }
command -v dpkg-deb >/dev/null || { echo "needs dpkg-deb"; exit 1; }

TMP=$(mktemp -d /tmp/lyra-efi.XXXXXX)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"
echo "== downloading shim-signed / grub-efi-amd64-signed"
apt-get download shim-signed grub-efi-amd64-signed 2>&1 | grep -E "^Get:|^Fetched" || true
[ -n "$(ls *.deb 2>/dev/null)" ] || { echo "download failed"; exit 1; }

for d in *.deb; do dpkg-deb -x "$d" root; done

S="$TMP/root/usr/lib/shim"
G="$TMP/root/usr/lib/grub/x86_64-efi-signed"

[ -f "$S/shimx64.efi.signed.latest" ] || { echo "shim binary not found"; exit 1; }
[ -f "$G/grubx64.efi.signed" ] || { echo "grub binary not found"; exit 1; }

cd "$OLDPWD"
mkdir -p vendor/efi
cp "$S/shimx64.efi.signed.latest" vendor/efi/BOOTX64.EFI
cp "$G/grubx64.efi.signed" vendor/efi/grubx64.efi
cp "$S/mmx64.efi" vendor/efi/mmx64.efi

cd vendor/efi
sha256sum BOOTX64.EFI grubx64.efi mmx64.efi > SHA256SUMS
echo "== signatures"
sbverify --list BOOTX64.EFI 2>/dev/null | grep -m1 "CN=Microsoft" || echo "  !! shim is not Microsoft-signed"
sbverify --list grubx64.efi 2>/dev/null | grep -m1 "CN=Canonical" || echo "  !! grub is not Canonical-signed"
ls -lh
