#!/bin/bash
# Build the record branch: a raw disk image, no ISO9660, no initrd separate
# from the boot tree.  Two boot paths are supported:
#
#   BOOT=raw    hand-written MBR + stage2, kernel appended at a fixed LBA
#               (the real thing: 1431 KiB, boots on a 1.44 MB floppy)
#   BOOT=grub   GRUB core.img + a tiny ext2 partition (control, ~2.2 MB)
#
# The ISO format costs about 860 KB of directory records, El Torito
# catalogues and padding before a single byte of payload is written - more
# than half the entire budget - which is why this branch does not use one.
set -e
cd "$(dirname "$0")/.."

BOOT=${BOOT:-raw}
KIMG=${KIMG:-vendor/record/bzImage}
OUT=${OUT:-lweios-record.img}
[ -f "$KIMG" ] || { echo "missing kernel: $KIMG (run tools/build-kernel-record.sh)"; exit 1; }

make -s VARIANT=record build/record/init

echo "== initramfs"
rm -rf rootfs-record
mkdir -p rootfs-record/{dev,proc,sys,tmp,etc}
cp build/record/init rootfs-record/init
strip --strip-all rootfs-record/init 2>/dev/null || true
chmod +x rootfs-record/init
printf 'nameserver 10.0.2.3\n' > rootfs-record/etc/resolv.conf
printf 'Lweios 0.9 (record) - one floppy, one kernel, no busybox\n' \
    > rootfs-record/etc/issue

# Fixed mtime + gzip -n so the archive is byte-for-byte reproducible: this
# branch is frozen, and a frozen image that changes size between builds is
# not much of a record.
(cd rootfs-record && find . -exec touch -h -d '@1794585600' {} + \
    && find . -print | cpio -o -H newc --reproducible --quiet 2>/dev/null \
    | gzip -9 -n > ../build/record-initramfs.cpio.gz)
echo "initrd : $(stat -c%s build/record-initramfs.cpio.gz) bytes"

case "$BOOT" in
grub)
    PART_LBA=320                       # 160 KB in, well past core.img
    PARTSZ=2048                        # KB
    echo "== ext2 boot partition"
    rm -rf boottree && mkdir -p boottree/boot/grub
    cp "$KIMG" boottree/boot/vmlinuz
    cp build/record-initramfs.cpio.gz boottree/boot/initramfs.cpio.gz
    cat > boottree/boot/grub/grub.cfg <<'EOF'
set timeout=0
set default=0
menuentry "Lweios (record)" {
    linux /boot/vmlinuz vga=0x318 quiet loglevel=3
    initrd /boot/initramfs.cpio.gz
}
EOF
    rm -f build/part.img
    truncate -s ${PARTSZ}K build/part.img
    mke2fs -q -F -b 1024 -I 128 -N 64 -m 0 -O ^resize_inode,^dir_index \
        build/part.img >/dev/null
    debugfs -w -R "mkdir /boot" build/part.img >/dev/null 2>&1
    debugfs -w -R "mkdir /boot/grub" build/part.img >/dev/null 2>&1
    debugfs -w -R "write boottree/boot/vmlinuz /boot/vmlinuz" build/part.img >/dev/null
    debugfs -w -R "write build/record-initramfs.cpio.gz /boot/initramfs.cpio.gz" \
        build/part.img >/dev/null
    debugfs -w -R "write boottree/boot/grub/grub.cfg /boot/grub/grub.cfg" \
        build/part.img >/dev/null

    echo "== core.img"
    grub-mkimage -O i386-pc -o build/core-record.img -p '(hd0,msdos1)/boot/grub' \
        biosdisk part_msdos ext2 normal linux echo test boot
    echo "core   : $(stat -c%s build/core-record.img) bytes"

    TOTAL=$(( (PART_LBA + PARTSZ * 2) * 512 ))
    rm -f "$OUT"
    head -c 446 /usr/lib/grub/i386-pc/boot.img > "$OUT"
    python3 - "$OUT" "$PART_LBA" "$((PART_LBA + PARTSZ * 2 - 1))" <<'PY'
import struct, sys
path, start, last = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
entry = bytearray(16)
entry[0] = 0x80
entry[1:4] = bytes([0x00, 0x02, 0x00])
entry[4] = 0x83
entry[5:8] = bytes([0xFE, 0xFF, 0xFF])
struct.pack_into("<II", entry, 8, start, last - start + 1)
with open(path, "r+b") as f:
    f.seek(446)
    f.write(entry)
    f.write(b"\x00" * 48)
    f.write(b"\x55\xaa")
PY
    dd if=build/core-record.img of="$OUT" bs=512 seek=1 conv=notrunc status=none
    dd if=build/part.img of="$OUT" bs=512 seek=$PART_LBA conv=notrunc status=none
    truncate -s "$TOTAL" "$OUT"
    ;;
raw)
    KIMG=${KIMG:-vendor/record/bzImage}
    [ -f "$KIMG" ] || { echo "missing kernel: $KIMG"; exit 1; }
    KSZ=$(stat -c%s "$KIMG")
    KSEC=$(( (KSZ + 511) / 512 ))
    ISZ=$(stat -c%s build/record-initramfs.cpio.gz)
    ISEC=$(( (ISZ + 511) / 512 ))
    ILBA=$(( 9 + KSEC ))

    echo "== stages"
    nasm -f bin boot/stage1.asm -o build/stage1.bin
    nasm -f bin boot/stage2.asm -o build/stage2.bin
    python3 - "$KSEC" "$ILBA" "$ISEC" "$ISZ" <<'PY'
import struct, sys
ks, il, isz, ib = (int(x) for x in sys.argv[1:5])
p = "build/stage2.bin"
d = bytearray(open(p, "rb").read())
for magic, val in ((b"\xEF\xBE\xAD\xDE", ks),
                   (b"\xE0\xBE\xAD\xDE", il),
                   (b"\xE1\xBE\xAD\xDE", isz),
                   (b"\xE2\xBE\xAD\xDE", ib)):
    i = d.find(magic)
    assert i > 0, f"marker {magic!r} not found"
    struct.pack_into("<I", d, i, val)
open(p, "wb").write(d)
print(f"stage2: kernel {ks} sec @ LBA 9, initrd {ib} bytes / {isz} sec @ LBA {il}")
PY
    echo "stage1 : $(stat -c%s build/stage1.bin) bytes"
    echo "stage2 : $(stat -c%s build/stage2.bin) bytes"
    echo "kernel : $KSZ bytes ($KSEC sectors)"
    echo "initrd : $ISZ bytes ($ISEC sectors)"

    TOTAL=$(( (9 + KSEC + ISEC) * 512 ))
    rm -f "$OUT"
    cat build/stage1.bin > "$OUT"
    dd if=build/stage2.bin of="$OUT" bs=512 seek=1 conv=notrunc status=none
    dd if="$KIMG" of="$OUT" bs=512 seek=9 conv=notrunc status=none
    dd if=build/record-initramfs.cpio.gz of="$OUT" bs=512 seek=$ILBA conv=notrunc status=none
    truncate -s "$TOTAL" "$OUT"
    ;;
*)
    echo "unknown BOOT=$BOOT"; exit 1
    ;;
esac

echo
echo "branch : record"
echo "kernel : $(stat -c%s "$KIMG") bytes"
echo "init   : $(stat -c%s rootfs-record/init) bytes"
echo "initrd : $(stat -c%s build/record-initramfs.cpio.gz) bytes"
echo "image  : $OUT ($(stat -c%s "$OUT") bytes = $(( $(stat -c%s "$OUT") / 1024 )) KiB)"
echo "floppy : $(( $(stat -c%s "$OUT") * 100 / 1474560 ))% of a 1.44 MB disk"
