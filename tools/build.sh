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
KVER=$(V KERNEL_VERSION)
KIMG=$(V KERNEL_IMAGE)
KMOD=$(V KERNEL_MODULE)
DMOD=$(V DISK_MODULE)
FLAVOR=$(V KERNEL_FLAVOR)
ISO_NAME=$(V ISO_NAME)

[ -f "$KIMG" ] || { echo "missing kernel: $KIMG"; exit 1; }
if [ -n "$KMOD" ] && [ ! -f "$KMOD" ]; then
    echo "missing module: $KMOD"; exit 1
fi

# The target must be spelled the way the rule spells it: an absolute
# "$PWD/build/..." does not match, and make then reports "nothing to be done"
# for a file that no rule covers - a silent stale binary.
make -s VARIANT="$VARIANT" "build/$VARIANT/init"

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
    make -s VARIANT="$VARIANT" wm
    cp "build/$VARIANT/lyra-wm" rootfs/usr/bin/lyra-wm
    chmod +x rootfs/usr/bin/xterm rootfs/usr/bin/xkbcomp rootfs/usr/bin/xeyes \
             rootfs/usr/bin/lyra-wm rootfs/usr/lib/xorg/Xorg
    echo "x11    : $(du -sh vendor/x11 | cut -f1) ($(find vendor/x11 -type f | wc -l) files)"
fi

# Every module the branch ships, not a hand-picked few.  The storage,
# input and network lists in init load what exists and ignore the rest, so
# a machine with an NVMe disk or a Realtek NIC works without a rebuild.
if [ -n "$KMOD" ]; then
    for m in "vendor/$BRANCH"/*.ko; do
        [ -e "$m" ] && cp "$m" rootfs/lib/
    done
    echo "mods   : $(ls rootfs/lib/*.ko 2>/dev/null | wc -l) modules, $(du -sh rootfs/lib | cut -f1)"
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

cat > rootfs/etc/welcome.txt <<'EOS'
欢迎使用 Lyra 1.0。

这个终端现在能显示中文：GB2312 一级字库，16×17 点阵，一个汉字占两格。
文件名、日志、README 里的中文都能正常显示，不需要额外的字体包。

  cat /etc/welcome.txt    再看一遍
  uname -a                看看内核
EOS

cat > rootfs/etc/issue <<EOF
Lyra 1.0 ($BRANCH)  ·  $FLAVOR  ·  输入 uname -a 看看内核
EOF

printf 'nameserver 10.0.2.3\n' > rootfs/etc/resolv.conf

# The Mozilla root store: 216 KB that turns https from "encrypted" into
# "encrypted with the right server".  minimal carries it too - a system that
# can install software over TLS should be able to check what it fetched.
mkdir -p rootfs/etc/ssl/certs
cp vendor/ca-certificates.crt rootfs/etc/ssl/certs/ca-certificates.crt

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

# The GRUB skin.  Bitmaps are checked in (regenerated by
# tools/gen-grub-theme.py); theme.txt carries the branch's kernel version, so
# it is rendered per variant rather than copied verbatim.
mkdir -p iso/boot/grub/themes/lyra
cp boot/grub/themes/lyra/*.png boot/grub/themes/lyra/*.pf2 \
   iso/boot/grub/themes/lyra/
sed -e "s|@TITLE@|$TITLE|" -e "s|@KERNEL@|$KVER|" \
    boot/grub/themes/lyra/theme.txt > iso/boot/grub/themes/lyra/theme.txt
echo "theme  : $(du -sh boot/grub/themes/lyra | cut -f1)"

# GRUB pieces the installer copies onto the target disk.  core.img embeds the
# modules it needs (ext2, normal, linux, all_video, plus the graphical menu)
# because the installed system has no /boot/grub/i386-pc directory - only a
# config file.  gfxmenu/png/font are what turn theme.txt into pixels; without
# them the disk would boot to a text menu that complains about a missing
# "theme" command.
grub-mkimage -O i386-pc -o iso/boot/grub/core.img     -p '(hd0,msdos1)/boot/grub' \
    biosdisk part_msdos ext2 normal linux search configfile all_video echo test boot \
    gfxterm gfxmenu png font
cp /usr/lib/grub/i386-pc/boot.img iso/boot/grub/boot.img
echo "core   : $(stat -c%s iso/boot/grub/core.img) bytes"

# Only the modules the menu actually needs: no unicode.pf2 (2.4 MB), no
# locales, no EFI image.  The theme's own fonts ride in /boot/grub/themes.
grub-mkrescue -o "$ISO_NAME" iso \
    --fonts="" --locales="" --themes="" \
    --install-modules="normal linux echo all_video gfxterm gfxmenu png font iso9660 biosdisk part_msdos search configfile test" \
    >/dev/null 2>&1

echo "branch : $BRANCH"
echo "kernel : $KIMG ($(stat -c%s "$KIMG") bytes)"
echo "init   : $(stat -c%s rootfs/init) bytes (stripped)"
echo "initrd : $(stat -c%s build/initramfs.cpio.gz) bytes"
echo "iso    : $ISO_NAME ($(stat -c%s "$ISO_NAME") bytes)"
