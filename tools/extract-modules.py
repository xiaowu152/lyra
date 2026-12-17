#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Extract a set of kernel modules (plus their dependencies) from an Arch
kernel package into vendor/<branch>/ as plain .ko files.

Arch packages do not ship modules.dep and this sandbox has no depmod, so the
dependency graph is read straight out of each module's .modinfo section.
build.sh later runs busybox depmod on the result to produce modules.dep and
modules.alias inside the image; init probes /sys/bus/*/devices/*/modalias and
hands each one to busybox modprobe, so a module only loads when its hardware
is present.

The list is deliberately broad: a live disc that boots on the machine in
front of the user is the whole point.  Wi-Fi, sound and webcams are still out
(no firmware, no userspace stack).
"""
import os, subprocess, sys

PKG, VER, KROOT, OUT = sys.argv[1:5]

WANT_TEXT = """
# storage: SATA/IDE, NVMe, USB, CD-ROM, SD cards, a few RAID HBAs
nvme nvme-core nvme-auth nvme-keyring
ata_piix ata_generic pata_acpi pata_atiixp pata_amd pata_via pata_sis
pata_jmicron pata_marvell pata_serverworks pata_sil680 pata_cmd64x
pata_oldpiix pata_mpiix
sr_mod cdrom sg st ses raid_class scsi_transport_sas scsi_transport_fc
scsi_transport_spi isofs usb-storage uas
vmd megaraid_sas mpt3sas aacraid hpsa smartpqi
mmc_core sdhci sdhci-pci sdhci-acpi mmc_block rtsx_pci rtsx_pci_sdmmc
rtsx_usb rtsx_usb_sdmmc

# filesystems a real disk or USB stick may carry
xfs f2fs vfat fat exfat ntfs3 udf squashfs overlay nls_utf8 nls_iso8859-1
nls_cp936

# wired Ethernet: desktop, laptop, server, USB dongles, every VM NIC
e1000 e1000e igb igc ixgbe ixgbevf i40e iavf ice fm10k igbvf
r8169 8139too 8139cp rtase tg3 bnx2 bnx2x bnxt_en typhoon
alx atl1c atl1e atl2 atlantic sky2 skge via-rhine via-velocity sis900
sis190 forcedeth pcnet32 3c59x tulip uli526x sundance fealnx jme et131x
natsemi ns83820 amd8111e
vmxnet3 virtio_net hv_netvsc ena gve
usbnet cdc_ether cdc_ncm rndis_host r8152 ax88179_178a asix

# display: real GPUs and every VM's virtual adapter
i915 xe amdgpu radeon nouveau ast mgag200
vmwgfx vboxvideo qxl bochs cirrus-qemu virtio-gpu hyperv_drm vkms
gma500_gfx udl

# input
psmouse i2c-hid i2c-hid-acpi hid-multitouch hid-logitech-dj
hid-logitech-hidpp hid-microsoft hid-apple hid-elan elan_i2c

# virtio and hypervisor guests
virtio_input virtio_balloon vboxguest vboxsf vmw_pvscsi vmw_vmci
hv_storvsc hv_utils
"""

WANT = []
for line in WANT_TEXT.splitlines():
    WANT += line.split("#", 1)[0].split()

index = {}
for dirpath, _, files in os.walk(os.path.join(KROOT, "usr/lib/modules", VER, "kernel")):
    for f in files:
        if f.endswith(".ko.zst"):
            index[f[:-7]] = os.path.join(dirpath, f)   # 'e1000' -> path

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
# The kernel package version is pinned in variants/*.mk; modules from an
# older kernel must not linger next to the new ones.
for f in os.listdir(OUT):
    if f.endswith(".ko"):
        os.unlink(os.path.join(OUT, f))

total = 0
for n in sorted(seen):
    dst = os.path.join(OUT, n + ".ko")
    subprocess.run(["zstd", "-d", "-q", "-f", index[n], "-o", dst], check=True)
    total += os.path.getsize(dst)
print("  %d modules, %.1f MB" % (len(seen), total / 1048576))
