#!/bin/bash
# SPDX-License-Identifier: MIT
# Fetch the prebuilt distribution kernels used by the latest and stable
# branches.  They are the stock Arch Linux packages - no patching, no
# recompiling.  The minimal branch does not use this script; its kernel is
# built by tools/build-kernel.sh.
#
# The package is 150 MB and we want five of it: vmlinuz and the modules a
# machine actually needs.  tools/extract-modules.py reads the dependency
# graph out of each module's .modinfo (Arch ships no modules.dep, because
# depmod runs on install) and copies the closure as plain .ko files.
#
#   tools/fetch-kernels.sh          # download into build/pkg, unpack into vendor/
#   MIRROR=https://... tools/fetch-kernels.sh
set -e
cd "$(dirname "$0")/.."

MIRROR=${MIRROR:-https://mirrors.tuna.tsinghua.edu.cn/archlinux/core/os/x86_64}
CACHE=${CACHE:-build/pkg}

fetch_one() {
    local branch=$1 pkg=$2 ver=$3
    local dir="vendor/$branch" work="$CACHE/x-$branch"

    if [ -f "$dir/vmlinuz" ] && ls "$dir"/*.ko >/dev/null 2>&1; then
        echo "$branch: already present"
        return
    fi

    mkdir -p "$CACHE" "$dir"
    if [ ! -f "$CACHE/$pkg" ]; then
        echo "$branch: downloading $pkg"
        curl -fL --progress-bar -o "$CACHE/$pkg" "$MIRROR/$pkg"
    fi

    rm -rf "$work"
    mkdir -p "$work"
    echo "$branch: unpacking"
    tar --zstd -xf "$CACHE/$pkg" -C "$work" \
        "usr/lib/modules/$ver/kernel" "usr/lib/modules/$ver/vmlinuz"

    cp "$work/usr/lib/modules/$ver/vmlinuz" "$dir/vmlinuz"
    python3 tools/extract-modules.py "$CACHE/$pkg" "$ver" "$work" "$dir"
    echo "$branch: $(stat -c%s "$dir/vmlinuz") bytes kernel, $(ls "$dir"/*.ko | wc -l) modules"
}

fetch_one latest linux-7.3.6.arch1-1-x86_64.pkg.tar.zst 7.3.6-arch1-1
fetch_one stable linux-lts-6.18.65-1-x86_64.pkg.tar.zst 6.18.65-1-lts

echo "done. minimal kernel: KSRC=<kernel source> tools/build-kernel.sh"
