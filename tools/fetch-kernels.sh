#!/bin/bash
# Fetch the prebuilt distribution kernels used by the latest and stable
# branches.  They are the stock Arch Linux packages - no patching, no
# recompiling.  The minimal branch does not use this script; its kernel is
# built by tools/build-kernel.sh.
#
#   tools/fetch-kernels.sh          # download into vendor/
#   MIRROR=https://... tools/fetch-kernels.sh
set -e
cd "$(dirname "$0")/.."

MIRROR=${MIRROR:-https://mirrors.tuna.tsinghua.edu.cn/archlinux/core/os/x86_64}
CACHE=${CACHE:-build/pkg}

fetch_one() {
    local branch=$1 pkg=$2 ver=$3
    local dir="vendor/$branch"
    if [ -f "$dir/vmlinuz" ] && [ -f "$dir/e1000.ko" ] && [ -f "$dir/isofs.ko" ]; then
        echo "$branch: already present"
        return
    fi
    mkdir -p "$CACHE" "$dir"
    if [ ! -f "$CACHE/$pkg" ]; then
        echo "$branch: downloading $pkg"
        curl -L --progress-bar -o "$CACHE/$pkg" "$MIRROR/$pkg"
    fi
    rm -rf "$CACHE/x-$branch"
    mkdir -p "$CACHE/x-$branch"
    tar --zstd -xf "$CACHE/$pkg" -C "$CACHE/x-$branch" \
        "usr/lib/modules/$ver/vmlinuz" \
        "usr/lib/modules/$ver/kernel/drivers/net/ethernet/intel/e1000/e1000.ko.zst" \
        "usr/lib/modules/$ver/kernel/drivers/ata/ata_piix.ko.zst" \
        "usr/lib/modules/$ver/kernel/drivers/cdrom/cdrom.ko.zst" \
        "usr/lib/modules/$ver/kernel/drivers/scsi/sr_mod.ko.zst" \
        "usr/lib/modules/$ver/kernel/fs/isofs/isofs.ko.zst" \
        "usr/lib/modules/$ver/kernel/drivers/input/mouse/psmouse.ko.zst"
    cp "$CACHE/x-$branch/usr/lib/modules/$ver/vmlinuz" "$dir/vmlinuz"
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/drivers/net/ethernet/intel/e1000/e1000.ko.zst" \
        -o "$dir/e1000.ko"
    # disk + CD-ROM stack, all modules in the Arch kernels
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/drivers/ata/ata_piix.ko.zst" -o "$dir/ata_piix.ko"
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/drivers/cdrom/cdrom.ko.zst" -o "$dir/cdrom.ko"
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/drivers/scsi/sr_mod.ko.zst" -o "$dir/sr_mod.ko"
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/fs/isofs/isofs.ko.zst" -o "$dir/isofs.ko"
    # the pointer: the Arch kernels build psmouse as a module and i8042
    # itself is built in, so this one file is the whole difference between
    # a cursor and no cursor
    zstd -d -q -f "$CACHE/x-$branch/usr/lib/modules/$ver/kernel/drivers/input/mouse/psmouse.ko.zst" -o "$dir/psmouse.ko"
    echo "$branch: vmlinuz $(stat -c%s "$dir/vmlinuz") bytes"
}

fetch_one latest linux-7.3.4.arch1-1-x86_64.pkg.tar.zst 7.3.4-arch1-1
fetch_one stable linux-lts-6.18.63-2-x86_64.pkg.tar.zst 6.18.63-2-lts

echo "done. minimal kernel: KSRC=<kernel source> tools/build-kernel.sh"
