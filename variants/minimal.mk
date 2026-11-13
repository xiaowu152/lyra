# minimal - the same LTS source, built from tinyconfig with only the drivers
# this system uses.  No module support, no ACPI, no SMP, lean font atlas.
VARIANT_BRANCH  := minimal
VARIANT_LABEL   := 最小
VARIANT_TITLE   := Lweios 1.1 (minimal)
KERNEL_IMAGE    := vendor/minimal/bzImage
KERNEL_MODULE   :=
DISK_MODULE     :=
KERNEL_VERSION  := 6.18.63-minimal
KERNEL_FLAVOR   := 自建 tinyconfig 内核 6.18.63 · 无模块 · 单核
KERNEL_NOTE     := 内核按最小配置自己裁剪 —— 只留能跑起来的部分
FONT_PROFILE    := lean
ISO_NAME        := lweios-minimal.iso
