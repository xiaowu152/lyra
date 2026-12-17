#!/bin/bash
# SPDX-License-Identifier: MIT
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
mkdir -p rootfs/{bin,dev,proc,sys,tmp,root,etc,lib,sbin}
cp "build/$VARIANT/init" rootfs/init
# a home that looks like a home: the desktop scans /root/Desktop, and the
# file manager's 主目录 place expects the usual folders to exist
mkdir -p rootfs/root/Desktop rootfs/root/Documents rootfs/root/Downloads \
         rootfs/root/Pictures rootfs/root/Music rootfs/root/Videos
cat > rootfs/root/Desktop/欢迎.txt <<'EOS'
这是 Lyra 的桌面。

左边的图标是主目录、桌面和文件系统；插着光盘时还会多一个“光盘”。
双击文件夹会用文件管理器打开它，双击文件会打开文件所在的目录。

把自己的文件放进 /root/Desktop，它们就会出现在桌面上。
EOS
strip --strip-all rootfs/init 2>/dev/null || true
cp vendor/busybox rootfs/bin/busybox
[ -f "build/$VARIANT/https" ] && cp "build/$VARIANT/https" rootfs/bin/https
# the component client and the place it looks for a repository
cp src/lyrapkg rootfs/bin/lyrapkg

# The installer writes an ESP on UEFI machines, and it needs the signed
# chain as plain files (it cannot read them out of efi.img).  4.4 MB in the
# initramfs, about 2 MB compressed - the price of installing without vfat.
if [ -d vendor/efi ] && [ -f keys/lyra.cer ]; then
    mkdir -p rootfs/usr/share/efi
    cp vendor/efi/BOOTX64.EFI vendor/efi/grubx64.efi vendor/efi/mmx64.efi \
       rootfs/usr/share/efi/
    cp keys/lyra.cer rootfs/usr/share/efi/
    echo "efi-src: shim + grub + mm + cert for the ESP writer"
fi
chmod +x rootfs/bin/lyrapkg
cat > rootfs/etc/lyrapkg.conf <<EOS
# where the optional components live.  The live disc and a typical install
# both carry a copy, so this URL only matters on a pocket install or when
# the repository has moved.  The public one is a static copy of repo/ on
# GitHub Pages; point this elsewhere to use a mirror.
LYRAPKG_URL=https://xiaowu152.github.io/lyra/repo
EOS
# The X11 layer, when the branch carries one: a server and a terminal that
# are not ours, and the window manager that is.  Fetched by
# tools/fetch-x11.sh; its absence is not an error, the framebuffer desktop
# simply stays the only desktop.
WITH_X11=$(V WITH_X11)
if [ "$WITH_X11" = 1 ] && [ -d vendor/x11 ]; then
    cp -a vendor/x11/. rootfs/
    mkdir -p rootfs/etc/X11 rootfs/etc/lyra rootfs/tmp rootfs/run
    make -s VARIANT="$VARIANT" wm fm term xapps
    cp "build/$VARIANT/lyra-wm" rootfs/usr/bin/lyra-wm
    cp "build/$VARIANT/lyra-fm" rootfs/usr/bin/lyra-fm
    cp "build/$VARIANT/lyra-term" rootfs/usr/bin/lyra-term
    cp "build/$VARIANT/lyra-store" rootfs/usr/bin/lyra-store
    cp "build/$VARIANT/lyra-install" rootfs/usr/bin/lyra-install
    mkdir -p rootfs/usr/share/app
    printf '文件管理器\n/usr/bin/lyra-fm\ntype=gui\n' > rootfs/usr/share/app/lyra-fm.entry
    printf '终端\n/usr/bin/xterm\ntype=gui\n' > rootfs/usr/share/app/xterm.entry
    printf '组件目录\n/usr/bin/lyra-store\ntype=gui\n' > rootfs/usr/share/app/lyra-store.entry
    chmod +x rootfs/usr/bin/xterm rootfs/usr/bin/xkbcomp rootfs/usr/bin/xeyes \
             rootfs/usr/bin/lyra-wm rootfs/usr/bin/lyra-fm rootfs/usr/bin/lyra-term \
             rootfs/usr/bin/lyra-store rootfs/usr/bin/lyra-install rootfs/usr/lib/xorg/Xorg
    echo "x11    : $(du -sh vendor/x11 | cut -f1) ($(find vendor/x11 -type f | wc -l) files)"
fi

# Every module the branch ships, in /lib/modules/<release>/ with the
# modules.dep and modules.alias busybox depmod generates.  init probes each
# device's modalias and busybox modprobe resolves dependencies; the kernel
# itself calls /sbin/modprobe when a filesystem module is needed later.
if [ -n "$KMOD" ]; then
    mkdir -p "rootfs/lib/modules/$KVER" rootfs/sbin
    cp "vendor/$BRANCH"/*.ko "rootfs/lib/modules/$KVER/"
    ./vendor/busybox depmod -b rootfs "$KVER"
    ln -sfn ../bin/busybox rootfs/sbin/modprobe
    echo "mods   : $(ls "rootfs/lib/modules/$KVER"/*.ko | wc -l) modules, $(du -sh rootfs/lib/modules | cut -f1)"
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

cat > rootfs/etc/welcome.txt <<EOS
欢迎使用 Lyra $VERSION。

这个终端现在能显示中文：GB2312 一级字库，16×17 点阵，一个汉字占两格。
文件名、日志、README 里的中文都能正常显示，不需要额外的字体包。

  cat /etc/welcome.txt    再看一遍
  uname -a                看看内核
EOS

cat > rootfs/etc/issue <<EOF
Lyra $VERSION ($BRANCH)  ·  $FLAVOR  ·  输入 uname -a 看看内核
EOF

printf 'nameserver 10.0.2.3\n' > rootfs/etc/resolv.conf

# The Mozilla root store: 216 KB that turns https from "encrypted" into
# "encrypted with the right server".  minimal carries it too - a system that
# can install software over TLS should be able to check what it fetched.
mkdir -p rootfs/etc/ssl/certs
cp vendor/ca-certificates.crt rootfs/etc/ssl/certs/ca-certificates.crt

# Licences travel with the disc.  MIT/BSD/Apache want their notices kept,
# GPL wants the source or a written offer, OFL wants its text beside the
# derived bitmap fonts.  SOURCES.md is the index from binary back to source.
mkdir -p rootfs/usr/share/licenses/lyra
cp LICENSE LICENSES.md THIRD-PARTY.md SOURCES.md rootfs/usr/share/licenses/lyra/
cp LICENSES/*.txt rootfs/usr/share/licenses/lyra/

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

# ---- the disc boots two ways -----------------------------------------
# BIOS: a 107 KB El Torito image that finds /boot/grub on the ISO9660.
printf 'set root=(cd)\nset prefix=(cd)/boot/grub\nnormal\n' > build/early.cfg
grub-mkimage -O i386-pc-eltorito -p /boot/grub -c build/early.cfg \
    -o iso/boot/grub/eltorito.img biosdisk iso9660 normal \
    all_video gfxterm gfxmenu png font part_msdos search configfile test echo linux boot

# UEFI: Microsoft-signed shim -> Canonical-signed GRUB -> our signed kernel.
# The shim is the one piece we cannot sign: firmware trusts Microsoft's UEFI
# CA, that CA signs Ubuntu's shim, and the shim's vendor certificate accepts
# Canonical's grubx64.efi.  Lyra signs the kernel with keys/lyra.key; that
# certificate has to be enrolled once (firmware db or MOK) before Secure Boot
# lets it through.  Without vendor/efi the disc stays BIOS-only.
if [ -d vendor/efi ] && [ -f keys/lyra.key ] && [ -f keys/lyra.cer ]; then
    sbsign --key keys/lyra.key --cert keys/lyra.crt \
        --output iso/boot/vmlinuz "$KIMG" 2>/dev/null \
        || { echo "warn   : $KIMG has no PE header - signed kernel skipped"; \
             cp "$KIMG" iso/boot/vmlinuz; }

    rm -rf build/esp build/efi.img
    mkdir -p build/esp/EFI/BOOT build/esp/EFI/ubuntu
    cp vendor/efi/BOOTX64.EFI build/esp/EFI/BOOT/BOOTX64.EFI
    cp vendor/efi/grubx64.efi  build/esp/EFI/BOOT/grubx64.efi
    cp vendor/efi/mmx64.efi    build/esp/EFI/BOOT/mmx64.efi
    cp keys/lyra.cer           build/esp/EFI/BOOT/lyra.cer
    cat > build/esp/EFI/ubuntu/grub.cfg <<'GRUBCFG'
search --file --set=root /boot/grub/grub.cfg
set prefix=($root)/boot/grub
configfile ($root)/boot/grub/grub.cfg
GRUBCFG
    # Canonical's GRUB has prefix (cd0)/EFI/ubuntu, so the copy on the
    # ISO9660 root is the one that actually runs; the ESP copy is there for
    # a future disk install.
    mkdir -p iso/EFI/ubuntu
    cp build/esp/EFI/ubuntu/grub.cfg iso/EFI/ubuntu/grub.cfg
    cp keys/lyra.cer iso/lyra.cer
    mkfs.vfat -F 16 -s 2 -n LYRAEFI -C build/efi.img 8192 >/dev/null
    mcopy -s -i build/efi.img build/esp/EFI ::/
    cp build/efi.img iso/efi.img
    echo "efi    : shim(MS) + grub(Canonical) + kernel(Lyra), $(stat -c%s build/efi.img) bytes ESP"
else
    echo "warn   : vendor/efi or keys/ missing - building a BIOS-only disc"
fi

# -b/-efi-boot replace grub-mkrescue: it insists on building its own EFI
# image, and that image would be an unsigned GRUB instead of the shim chain.
xorriso -as mkisofs -graft-points \
    -b boot/grub/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
    --grub2-boot-info --grub2-mbr /usr/lib/grub/i386-pc/boot_hybrid.img \
    --efi-boot efi.img -efi-boot-part --efi-boot-image \
    --protective-msdos-label -o "$ISO_NAME" -r iso \
    --sort-weight 0 / --sort-weight 1 /boot >/dev/null

echo "branch : $BRANCH"
echo "kernel : $KIMG ($(stat -c%s "$KIMG") bytes)"
echo "init   : $(stat -c%s rootfs/init) bytes (stripped)"
echo "initrd : $(stat -c%s build/initramfs.cpio.gz) bytes"
echo "iso    : $ISO_NAME ($(stat -c%s "$ISO_NAME") bytes)"
