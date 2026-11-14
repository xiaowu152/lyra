#!/bin/bash
# Build the kernel used by the "record" branch.
#
# This one optimises for one number: the size of the finished image.  It is
# 32-bit (roughly 40% less code than the same config in long mode), it drops
# the entire DRM subsystem in favour of the 30 KB VESA framebuffer driver,
# and it has no block layer at all - no ATA, no SCSI, no ext4, no ISO9660 -
# because this branch boots from a raw image with the initramfs compiled in
# and never touches a disk.
#
# Usage:  KSRC=/tmp/linux-6.18.63 tools/build-kernel-record.sh
# Result: vendor/record/bzImage
set -e
cd "$(dirname "$0")/.."

SRC=${KSRC:-/tmp/linux-6.18.63}
OUT=${KOUT:-$PWD/build/kernel-record}
JOBS=${JOBS:-$(nproc)}

[ -d "$SRC" ] || { echo "kernel source not found: $SRC (set KSRC=)"; exit 1; }
mkdir -p "$OUT"

# tinyconfig wipes .config, so only pay for it once.  The option list below
# is idempotent and is re-applied on every run.
if [ ! -f "$OUT/.config" ]; then
    echo "== tinyconfig (32-bit)"
    make -C "$SRC" O="$OUT" ARCH=x86 tinyconfig >/dev/null
else
    echo "== reusing $OUT/.config"
fi

echo "== enabling options"
C="$SRC/scripts/config --file $OUT/.config"
$C -e BUG -e MULTIUSER -e FUTEX -e BINFMT_ELF \
   -e PROC_FS -e DEVTMPFS -e DEVTMPFS_MOUNT \
   -e BLK_DEV_INITRD -e RD_GZIP \
   -e TTY -e UNIX98_PTYS \
   -e INPUT -e INPUT_KEYBOARD -e KEYBOARD_ATKBD -e SERIO -e SERIO_I8042 -e INPUT_EVDEV \
   -e FB -e FB_VESA \
   -e NET -e INET -e NETDEVICES -e E1000 -e NET_VENDOR_INTEL -e PCI \
   -e CC_OPTIMIZE_FOR_SIZE -e KERNEL_XZ \
   -d MODULES -d DEBUG_INFO -d DEBUG_KERNEL -d IKCONFIG -d CGROUPS -d AUDIT \
   -d SECURITY -d NAMESPACES -d SWAP -d ACPI -d SMP -d SOUND -d USB_SUPPORT \
   -d DRM -d BLOCK -d SCSI -d ATA -d EXT4_FS -d ISO9660_FS -d MSDOS_PARTITION \
   -d SERIAL_8250 -d VGA_CONSOLE -d RTC_CLASS -d PCI_MSI \
   -d PRINTK -d FRAMEBUFFER_CONSOLE -d FONT_8x16 -d SYSFS -d TMPFS -d SHMEM \
   -d PACKET -d UNIX -d VT -d VT_CONSOLE -d EPOLL -d SIGNALFD -d TIMERFD \
   -d EVENTFD -d BINFMT_SCRIPT -d X86_MCE -d NETFILTER -d INET_DIAG \
   -d IP_MULTIPLE_TABLES -d NET_SCHED -d NET_CLS -d CPU_FREQ

# If INITRD points at a directory, fold it into the kernel image.  The raw
# boot path has no initrd loader, and a single compressed image is smaller
# than a kernel plus a separately gzipped cpio archive.
if [ -n "$INITRD" ] && [ -d "$INITRD" ]; then
    $C --set-str INITRAMFS_SOURCE "$INITRD"
    $C -e INITRAMFS_COMPRESSION_GZIP
    echo "  initramfs: $INITRD"
else
    $C --set-str INITRAMFS_SOURCE ""
fi

# 16 KB printk ring instead of the 128 KB default; the boot log is useful
# but nothing reads more than the first screen of it.
$C --set-val LOG_BUF_SHIFT 14
$C -d LOG_CPU_MAX_BUF_SHIFT

echo "== olddefconfig"
make -C "$SRC" O="$OUT" ARCH=x86 olddefconfig >/dev/null

echo "== sanity check"
for k in FB_VESA INPUT_EVDEV KEYBOARD_ATKBD DEVTMPFS \
         DEVTMPFS_MOUNT BLK_DEV_INITRD RD_GZIP UNIX98_PTYS E1000 PCI; do
    v=$(grep -m1 "^CONFIG_$k=" "$OUT/.config" | cut -d= -f2)
    [ "$v" = "y" ] || { echo "  !! CONFIG_$k=$v (want y)"; exit 1; }
    echo "  CONFIG_$k=y"
done
grep -q "^CONFIG_64BIT=y" "$OUT/.config" && { echo "  !! still 64-bit"; exit 1; }
echo "  CONFIG_64BIT=n"

echo "== build (-j$JOBS)"
make -C "$SRC" O="$OUT" ARCH=x86 -j"$JOBS" bzImage

mkdir -p vendor/record
cp "$OUT/arch/x86/boot/bzImage" vendor/record/bzImage
echo "kernel : $(stat -c%s vendor/record/bzImage) bytes"
file vendor/record/bzImage
