#!/bin/bash
# Build one Lyra branch: initramfs (our init + busybox + optionally the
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
DMOD=$(V DISK_MODULE)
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
[ -f "build/$VARIANT/https" ] && cp "build/$VARIANT/https" rootfs/bin/https
# the component client and the place it looks for a repository
cp src/lyrapkg rootfs/bin/lyrapkg
chmod +x rootfs/bin/lyrapkg
cat > rootfs/etc/lyrapkg.conf <<EOS
# where the optional components live.  The live disc and a typical install
# both carry a copy, so this URL only matters on a pocket install or when
# the repository has moved.
LYRAPKG_URL=http://10.0.2.2:8000
EOS
# The X11 layer, when the branch carries one: a server and a terminal that
# are not ours, and the window manager that is.  Fetched by
# tools/fetch-x11.sh; its absence is not an error, the framebuffer desktop
# simply stays the only desktop.
WITH_X11=$(V WITH_X11)
if [ "$WITH_X11" = 1 ] && [ -d vendor/x11 ]; then
    cp -a vendor/x11/. rootfs/
    mkdir -p rootfs/etc/X11 rootfs/tmp rootfs/run
    cp boot/xorg.conf rootfs/etc/X11/xorg.conf
    make -s VARIANT="$VARIANT" wm
    cp "build/$VARIANT/lyra-wm" rootfs/usr/bin/lyra-wm
    chmod +x rootfs/usr/bin/xterm rootfs/usr/bin/xkbcomp rootfs/usr/bin/xeyes \
             rootfs/usr/bin/lyra-wm rootfs/usr/lib/xorg/Xorg
    echo "x11    : $(du -sh vendor/x11 | cut -f1) ($(find vendor/x11 -type f | wc -l) files)"
fi

if [ -n "$KMOD" ]; then cp "$KMOD" rootfs/lib/e1000.ko; fi
# the pointer driver, when this branch's kernel ships it as a module
[ -f "vendor/$BRANCH/psmouse.ko" ] && cp "vendor/$BRANCH/psmouse.ko" rootfs/lib/
if [ -n "$DMOD" ]; then
    cp "$DMOD" rootfs/lib/ata_piix.ko
    # the installer reads the ISO off /dev/sr0, which needs the CD-ROM stack
    libdir=$(dirname "$DMOD")
    for m in cdrom sr_mod isofs; do cp "$libdir/$m.ko" rootfs/lib/; done
fi
chmod +x rootfs/init rootfs/bin/busybox

# busybox --install creates absolute symlinks; rewrite them relative so the
# links also resolve inside the initramfs, where the build path does not exist.
(cd rootfs && ./bin/busybox --install -s ./bin)
for l in rootfs/bin/*; do
    [ -L "$l" ] && ln -sfn busybox "$l"
done

# busybox's own TLS dies with alert 20 against current servers, so https://
# goes to our mbedTLS client and everything else stays inside busybox.
rm -f rootfs/bin/wget
cat > rootfs/bin/wget <<'EOS'
#!/bin/sh
for a in "$@"; do
    case "$a" in https://*) exec /bin/https "$@";; esac
done
exec /bin/busybox wget "$@"
EOS
chmod +x rootfs/bin/wget

# a login shell picks this up, and a function beats busybox's built-in wget
if [ -x build/$VARIANT/https ]; then
    cat > rootfs/etc/profile <<'EOS'
wget() {
    case "$*" in
        *https://*) /bin/https "$@";;
        *) /bin/busybox wget "$@";;
    esac
}
EOS
fi

cat > rootfs/etc/issue <<EOF
Lyra 0.1 ($BRANCH)  ·  $FLAVOR  ·  输入 uname -a 看看内核
EOF

printf 'nameserver 10.0.2.3\n' > rootfs/etc/resolv.conf

(cd rootfs && find . | ./bin/busybox cpio -o -H newc 2>/dev/null | gzip -9 \
    > ../build/initramfs.cpio.gz)

mkdir -p iso/boot/grub
# the repository rides along on the disc: a live session can then install
# components with no network at all
if [ -d repo ]; then
    cp -r repo iso/repo
    echo "repo   : $(du -sh repo | cut -f1) ($(wc -l < repo/index) components)"
fi
cp "$KIMG" iso/boot/vmlinuz
cp build/initramfs.cpio.gz iso/boot/initramfs.cpio.gz
sed "s|@TITLE@|$TITLE|" boot/grub/grub.cfg > iso/boot/grub/grub.cfg

# GRUB pieces the installer copies onto the target disk.  core.img embeds the
# modules it needs (ext2, normal, linux, all_video) because the installed
# system has no /boot/grub/i386-pc directory - only a config file.
grub-mkimage -O i386-pc -o iso/boot/grub/core.img     -p '(hd0,msdos1)/boot/grub' \
    biosdisk part_msdos ext2 normal linux search configfile all_video echo test boot
cp /usr/lib/grub/i386-pc/boot.img iso/boot/grub/boot.img
echo "core   : $(stat -c%s iso/boot/grub/core.img) bytes"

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
