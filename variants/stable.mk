# stable - the LTS branch of the same distribution kernel.
VARIANT_BRANCH  := stable
VARIANT_LABEL   := 最稳定
VARIANT_TITLE   := Lyra $(VERSION) (stable)
KERNEL_IMAGE    := vendor/stable/vmlinuz
KERNEL_MODULE   := vendor/stable/e1000.ko
DISK_MODULE     := vendor/stable/ata_piix.ko
KERNEL_VERSION  := 6.18.65-1-lts
KERNEL_FLAVOR   := Arch Linux linux-lts 6.18.65 · LTS 长期支持 · 预编译
FONT_PROFILE    := full
ISO_NAME        := lyra-stable.iso
# 1 = carry the X11 layer (Xorg, xterm, the window manager)
WITH_X11        := 1
