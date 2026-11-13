#!/bin/bash
# Build one Lweios branch: initramfs (our init + busybox + optionally the
# e1000 module) wrapped in a GRUB ISO around a kernel.
#
# Nothing here compiles a kernel - except for the minimal branch, whose
# kernel comes from tools/build-kernel.sh.
#
#   tools/build.sh            # uses $VARIANT, default latest
set -e
cd "$(dirname "$0")/.."

VARIANT=${VARIANT:-$(make -s --no-print-directory print-VARIANT)}
V() { make -s --no-print-directory VARIANT="$VARIANT" print-$1; }

BRANCH=$(V VARIANT_BRANCH)
TITLE=$(V VARIANT_TITLE)
KIMG=$(V KERNEL_IMAGE)
KMOD=$(V KERNEL_MODULE)
FLAVOR=$(V KERNEL_FLAVOR)
ISO_NAME=$(V ISO_NAME)

[ -f "$KIMG" ] || { echo "missing kernel: $KIMG"; exit 1; }
if [ -n "$KMOD" ] && [ ! -f "$KMOD" ]; then
    echo "missing module: $KMOD"; exit 1
fi

make -s VARIANT="$VARIANT" "$PWD/build/$VARIANT/init"

rm -rf rootfs iso
mkdir -p rootfs/{bin,dev,proc,sys,tmp,root,etc,lib}
cp "build/$VARIANT/init" rootfs/init
strip --strip-all rootfs/init 2>/dev/null || true
cp vendor/busybox rootfs/bin/busybox
if [ -n "$KMOD" ]; then cp "$KMOD" rootfs/lib/e1000.ko; fi
chmod +x rootfs/init rootfs/bin/busybox

# busybox --install creates absolute symlinks; rewrite them relative so the
# links also resolve inside the initramfs, where the build path does not exist.
(cd rootfs && ./bin/busybox --install -s ./bin)
for l in rootfs/bin/*; do
    [ -L "$l" ] && ln -sfn busybox "$l"
done

cat > rootfs/etc/issue <<EOF
Lweios 1.1 ($BRANCH)  ·  $FLAVOR  ·  输入 uname -a 看看内核
EOF

printf 'nameserver 10.0.2.3\n' > rootfs/etc/resolv.conf

(cd rootfs && find . | ./bin/busybox cpio -o -H newc 2>/dev/null | gzip -9 \
    > ../build/initramfs.cpio.gz)

mkdir -p iso/boot/grub
cp "$KIMG" iso/boot/vmlinuz
cp build/initramfs.cpio.gz iso/boot/initramfs.cpio.gz
sed "s|@TITLE@|$TITLE|" boot/grub/grub.cfg > iso/boot/grub/grub.cfg

# Only the modules the menu actually needs: no unicode.pf2 (2.4 MB), no
# locales, no themes, no EFI image.  Costs nothing and removes 4 MB.
grub-mkrescue -o "$ISO_NAME" iso \
    --fonts="" --locales="" --themes="" \
    --install-modules="normal linux echo all_video gfxterm iso9660 biosdisk part_msdos search configfile test" \
    >/dev/null 2>&1

echo "branch : $BRANCH"
echo "kernel : $KIMG ($(stat -c%s "$KIMG") bytes)"
echo "init   : $(stat -c%s rootfs/init) bytes (stripped)"
echo "initrd : $(stat -c%s build/initramfs.cpio.gz) bytes"
echo "iso    : $ISO_NAME ($(stat -c%s "$ISO_NAME") bytes)"
