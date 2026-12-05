# Lyra 1.1

1.1 是 1.0 之后的第一个功能版，做的是两件被问得最多的事：**UEFI 能装到硬盘了**，
以及**桌面上终于有文件管理器了**。

## 安装器：GPT + ESP

1.0 的盘能在 UEFI 上启动，但安装器只会写 MBR，EFI-only 的机器装不进去。1.1 的
安装器读 `/sys/firmware/efi`，知道自己是怎么起来的：

| 启动方式 | 分区表 | 分区 |
|---|---|---|
| UEFI | 保护性 MBR + GPT（主表 + 备份表，CRC 都算） | 64 MB ESP（FAT32）+ ext2 数据区 |
| BIOS | MBR | 单分区 ext2，和 1.0 一样 |

ESP 里的东西和光盘上的 `efi.img` 一致：

```
EFI/BOOT/BOOTX64.EFI    微软签名的 shim
EFI/BOOT/GRUBX64.EFI    Canonical 的 GRUB
EFI/BOOT/MMX64.EFI      MokManager
EFI/BOOT/LYRA.CER       Lyra 的内核证书
EFI/ubuntu/GRUB.CFG     Canonical GRUB 的 prefix 就在这里
EFI/BOOT/GRUB.CFG       同一份，给不认 prefix 的固件
```

initramfs 里没有 `mkfs.vfat`，minimal 的内核也没编 vfat，所以 **FAT32 是安装器
自己写的**：BPB、FSInfo、双 FAT、8.3 目录项。ESP 只有 8.3 名字，省掉了长文件名，
目录写入不到一百行。

内核和 initramfs 仍然留在 ext2 上。`grub.cfg` 用
`search --file --set=root /boot/vmlinuz` 找根，不写 `(hd0,2)`——安装时是 hd0 的盘，
重启后可能变成 hd1，按文件找比按盘号找可靠。

## 文件管理器

dock 第三个图标（文件夹）现在打开的是 `lyra-fm`，不再是 `ls -la /` 的终端。

它和 `lyra-wm` 一样是个普通 X 客户端，但一个像素都不走 X 的绘图调用：`g_fb` 指向
XImage，路径栏、列表、预览全部由 `fb.c` / `font.c` / `icons.c` 画，所以它和开机页、
桌面是同一种质感，不是"另一个 GTK 程序"。

| 键 | 做什么 |
|---|---|
| ↑ ↓ / PgUp PgDn / Home End | 移动 |
| Enter | 进入目录，或预览文件（文本、二进制会说明） |
| Backspace | 上一级，光标停回刚才那个目录 |
| N | 新建目录 |
| D 两次 | 删除（第一次只提示） |
| R | 重命名 |
| C | 复制到当前目录（`名字.copy`，重名自动加数字） |
| Q / Esc | 退出 |

鼠标单击选中、双击进入。目录排在前面，右边是大小和修改时间；文件名太长会按像素
截断，不会顶到日期上。

## 其它

- 三个分支都重新构建：latest 53 MB、stable 52 MB、minimal 19 MB。每个大了 2–4 MB，
  主要是 initramfs 里多了一份签名链（4.4 MB，压缩后约 2 MB），供安装器写 ESP
- 版本号 1.1，登录页左下角能看到
- 安装确认页会写明这次是 GPT 还是 MBR、UEFI 还是 BIOS

## 实测

**UEFI（OVMF q35，Secure Boot 关）**

- 装到 2 GB 空盘：确认页显示 `GPT · ESP 64 MB + ext2 数据区`、
  `GRUB 2（UEFI · shim 签名链）`；六步全部完成
- 装完解析磁盘：主 GPT 头 CRC、分区项 CRC 都通过；ESP 分区 `2048..133119`，
  type GUID `C12A7328-…`；Linux 分区 `133120..`；备份头在最后一个扇区
- `mdir` 读 ESP：卷标 `LYRAEFI`，四个文件字节数正确（shim 966,664、GRUB 2,660,232、
  MokManager 856,280、证书 1,405），两份 `GRUB.CFG` 各 368 字节
- 拔掉光盘、只留硬盘，UEFI 启动到"输入密码"——问的是安装前设的那个密码，
  说明 `user.cpio.gz` 也跟着装过去了。输入后进 X 桌面

**BIOS（SeaBIOS，回归）**

- 同样装到空盘，确认页显示 `MBR · 单分区 ext2 · 1 MiB 对齐`、`GRUB 2（BIOS）`
- 拔盘后从 MBR 启动，到"输入密码"

**文件管理器**

- dock 点击文件夹图标，窗口从图标位置长出来，列出 `/` 的 13 个目录和 `init`
- 界面截图：`shots/1.1/02-file-manager.png`、`03-fm-from-dock.png`

## 升级

1.0 装好的机器不需要重装：把新盘的 `/boot/vmlinuz`、`/boot/initramfs.cpio.gz`
换掉即可，1.1 的 init 和 1.0 的 grub.cfg 兼容。想用 UEFI 安装，用新 ISO 重装一次。
