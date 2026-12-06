# minimal - the same LTS source, built from tinyconfig with only the drivers
# this system uses.  No module support, no ACPI, no SMP, lean font atlas.
VARIANT_BRANCH  := minimal
VARIANT_LABEL   := 最小
VARIANT_TITLE   := Lyra $(VERSION) (minimal)
KERNEL_IMAGE    := vendor/minimal/bzImage
KERNEL_MODULE   :=
DISK_MODULE     :=
KERNEL_VERSION  := 6.18.63-minimal
KERNEL_FLAVOR   := 自建 tinyconfig 内核 6.18.63 · 无模块 · SMP
FONT_PROFILE    := lean
ISO_NAME        := lyra-minimal.iso
# 1 = carry the X11 layer (Xorg, xterm, the window manager)
WITH_X11        := 0
