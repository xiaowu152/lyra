#!/bin/bash
# Build the kernel used by the "minimal" branch.
#
# The other two branches ship a distribution kernel untouched (17 MB of
# generic hardware support).  This one starts from `make tinyconfig` and
# switches on exactly the drivers Lweios needs: simpledrm + fbcon for the
# framebuffer, i8042/atkbd for the keyboard, e1000 for the NIC, devtmpfs and
# initramfs support.  Everything else - ACPI, modules, SMP, cgroups, sound,
# USB, most filesystems - stays out.
#
# Usage:  KSRC=/tmp/linux-6.18.63 tools/build-kernel.sh
# Result: vendor/minimal/bzImage
set -e
cd "$(dirname "$0")/.."

SRC=${KSRC:-/tmp/linux-6.18.63}
OUT=${KOUT:-$PWD/build/kernel-minimal}
JOBS=${JOBS:-$(nproc)}

[ -d "$SRC" ] || { echo "kernel source not found: $SRC (set KSRC=)"; exit 1; }
mkdir -p "$OUT"

echo "== tinyconfig"
make -C "$SRC" O="$OUT" ARCH=x86_64 tinyconfig >/dev/null

echo "== enabling options"
C="$SRC/scripts/config --file $OUT/.config"
$C -e 64BIT -e MMU -e PRINTK -e BUG -e MULTIUSER -e FUTEX -e EPOLL \
   -e SIGNALFD -e TIMERFD -e EVENTFD -e SHMEM -e BINFMT_ELF -e BINFMT_SCRIPT \
   -e PROC_FS -e SYSFS -e TMPFS -e DEVTMPFS -e DEVTMPFS_MOUNT \
   -e BLK_DEV_INITRD -e RD_GZIP \
   -e TTY -e VT -e VT_CONSOLE -e UNIX98_PTYS \
   -e SERIAL_8250 -e SERIAL_8250_CONSOLE -e VGA_CONSOLE \
   -e INPUT -e INPUT_KEYBOARD -e KEYBOARD_ATKBD -e SERIO -e SERIO_I8042 -e INPUT_EVDEV \
   -e INPUT_MOUSE -e MOUSE_PS2 -e SYSVIPC \
   -e FB -e FRAMEBUFFER_CONSOLE -e FRAMEBUFFER_CONSOLE_DETECT_PRIMARY -e FONT_8x16 \
   -e DRM -e DRM_SIMPLEDRM -e DRM_FBDEV_EMULATION -e DRM_CLIENT_DEFAULT_FBDEV \
   -e SYSFB_SIMPLEFB \
   -e NET -e INET -e PACKET -e UNIX -e NETDEVICES -e E1000 -e NET_VENDOR_INTEL \
   -e PCI -e RTC_CLASS -e RTC_DRV_CMOS -e RTC_HCTOSYS \
   -e BLOCK -e SCSI -e BLK_DEV_SD -e ATA -e ATA_PIIX -e ATA_GENERIC \
   -e CDROM -e BLK_DEV_SR -e ISO9660_FS -e EXT4_FS -e MSDOS_PARTITION \
   -e CC_OPTIMIZE_FOR_SIZE -e KERNEL_XZ \
   -d MODULES -d DEBUG_INFO -d DEBUG_KERNEL -d IKCONFIG -d CGROUPS -d AUDIT \
   -d SECURITY -d NAMESPACES -d SWAP -d ACPI -d SMP -d PCI_MSI -d SOUND -d USB_SUPPORT \
   -d DRM_CLIENT_LOG -d DRM_VESADRM -d DRM_EFIDRM

echo "== olddefconfig"
make -C "$SRC" O="$OUT" ARCH=x86_64 olddefconfig >/dev/null

echo "== sanity check"
for k in DRM_SIMPLEDRM DRM_FBDEV_EMULATION FRAMEBUFFER_CONSOLE E1000 DEVTMPFS \
         DEVTMPFS_MOUNT BLK_DEV_INITRD RD_GZIP UNIX98_PTYS KEYBOARD_ATKBD \
         BLOCK BLK_DEV_SD ATA_PIIX BLK_DEV_SR ISO9660_FS EXT4_FS MSDOS_PARTITION; do
    v=$(grep -m1 "^CONFIG_$k=" "$OUT/.config" | cut -d= -f2)
    [ "$v" = "y" ] || { echo "  !! CONFIG_$k=$v (want y)"; exit 1; }
    echo "  CONFIG_$k=y"
done

echo "== build (-j$JOBS)"
make -C "$SRC" O="$OUT" ARCH=x86_64 -j"$JOBS" bzImage

mkdir -p vendor/minimal
cp "$OUT/arch/x86/boot/bzImage" vendor/minimal/bzImage
echo "kernel : $(stat -c%s vendor/minimal/bzImage) bytes"
file vendor/minimal/bzImage
