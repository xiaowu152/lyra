# latest - the newest upstream kernel Arch ships, taken as-is.
VARIANT_BRANCH  := latest
VARIANT_LABEL   := 最新
VARIANT_TITLE   := Lyra $(VERSION) (latest)
KERNEL_IMAGE    := vendor/latest/vmlinuz
KERNEL_MODULE   := vendor/latest/e1000.ko
DISK_MODULE     := vendor/latest/ata_piix.ko
KERNEL_VERSION  := 7.3.6-arch1-1
KERNEL_FLAVOR   := Arch Linux linux 7.3.6-arch1-1 · 预编译 · 上游最新
FONT_PROFILE    := full
ISO_NAME        := lyra-latest.iso
# 1 = carry the X11 layer (Xorg, xterm, the window manager)
WITH_X11        := 1
