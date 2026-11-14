# record - ARCHIVED 2026-11-14, see README "归档：record".  Still buildable,
# still boots, just frozen; the other three branches keep moving.
#
# record - the size branch.  Everything in this variant exists to answer one
# question: how small can a Linux that still boots to a graphical screen,
# runs a shell and talks to the network actually get?  The answer is small
# enough to fit on a 1.44 MB floppy, which is the point.
#
# What it gives up: the installer (this one is live-only), busybox, 64-bit,
# DRM (VESA framebuffer instead), the block layer, and all but 233 code points.
VARIANT_BRANCH  := record
VARIANT_LABEL   := 纪录
VARIANT_TITLE   := Lweios 0.9 (record)
KERNEL_IMAGE    := vendor/record/bzImage
KERNEL_MODULE   :=
DISK_MODULE     :=
KERNEL_VERSION  := 6.18.63-record
KERNEL_FLAVOR   := 自建 32 位内核 · VESA · 无块设备层
KERNEL_NOTE     := 一张软盘装得下的完整 Linux
FONT_PROFILE    := record
ISO_NAME        := lweios-record.img
