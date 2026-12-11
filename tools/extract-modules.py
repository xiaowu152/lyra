#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Extract a set of kernel modules (plus their dependencies) from an Arch
kernel package into vendor/<branch>/ as plain .ko files.

Arch packages do not ship modules.dep and this sandbox has no depmod, so the
dependency graph is read straight out of each module's .modinfo section.
"""
import os, subprocess, sys, tempfile

PKG, VER, KROOT, OUT = sys.argv[1:5]

WANT = """
ahci libahci libata ata_piix ata_generic
sd_mod scsi_mod sr_mod cdrom isofs
nvme nvme-core nvme-auth t10-pi crc32c libcrc32c crc32c-intel
usbcore usbhid hid usb-common xhci_hcd xhci_pci xhci_pci_renesas
usb-storage uas ehci-hcd ehci-pci ohci-hcd ohci-pci
virtio virtio_ring virtio_pci virtio_pci_modern_dev virtio_pci_legacy_dev
virtio_net virtio_blk
e1000 e1000e r8169 8139too mii psmouse
""".split()

index = {}
for dirpath, _, files in os.walk(os.path.join(KROOT, "usr/lib/modules", VER, "kernel")):
    for f in files:
        if f.endswith(".ko.zst"):
            index[f[:-7]] = os.path.join(dirpath, f)   # 'ahci' -> path

missing = [w for w in WANT if w not in index]
if missing:
    print("  (not in this kernel: %s)" % " ".join(missing))

cache = {}
def modinfo_depends(name):
    if name in cache:
        return cache[name]
    data = subprocess.run(["zstd", "-dc", index[name]], capture_output=True).stdout
    dep = ""
    i = data.find(b"depends=")
    if i >= 0:
        j = data.find(b"\0", i)
        dep = data[i + 8:j].decode("ascii", "replace")
    cache[name] = dep
    return dep

seen, stack = set(), [w for w in WANT if w in index]
while stack:
    n = stack.pop()
    if n in seen or n not in index:
        continue
    seen.add(n)
    for d in modinfo_depends(n).split(","):
        d = d.strip()
        if d and d in index:
            stack.append(d)

os.makedirs(OUT, exist_ok=True)
total = 0
for n in sorted(seen):
    dst = os.path.join(OUT, n + ".ko")
    subprocess.run(["zstd", "-d", "-q", "-f", index[n], "-o", dst], check=True)
    total += os.path.getsize(dst)
print("  %d modules, %.1f MB" % (len(seen), total / 1048576))
