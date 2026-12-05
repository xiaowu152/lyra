# Lyra 1.0

第一个稳定版。0.1 是一个只在 QEMU 里成立的作品；1.0 把它变成一台
2015 年之后的 x86 机器能装、能用的系统：磁盘能看见、键鼠能动、网络能通、
开机要密码、终端能显示中文。

它仍然不是 Ubuntu。没有 udev、没有无线、没有合成器、没有输入法——
把边界写清楚，比假装没有边界更省彼此的时间。

## 下载

| 镜像 | 内核 | 大小 | 适合 |
|---|---|---|---|
| `lyra-1.0-latest.iso` | Linux 7.3.6-arch1-1 | 51.5 MB | 上游最新内核 + X11 桌面 |
| `lyra-1.0-stable.iso` | Linux 6.18.65-1-lts | 50.6 MB | LTS，只收修复 + X11 桌面 |
| `lyra-1.0-minimal.iso` | Linux 6.18.63（自建，SMP） | 17.4 MB | 最小，没有 X，纯自绘桌面 |

校验和见 `SHA256SUMS`，用 `sha256sum -c SHA256SUMS` 验证。

## UEFI 与安全启动

光盘现在两种固件都能启动。UEFI 这条链是微软签名的 shim → Canonical 签名的
GRUB → Lyra 签名的内核：

| 环节 | 谁签的 | 说明 |
|---|---|---|
| 固件 → shim | Microsoft UEFI CA | 出厂 Secure Boot 开着的机器直接放行 |
| shim → GRUB | Canonical | shim 内嵌的 vendor 证书只认 Canonical 的 GRUB |
| GRUB → 内核 | Lyra | `keys/lyra.cer` 要在固件 db 或 MOK 里注册一次 |

第一次开 Secure Boot 会在内核那一步报 `error: bad shim signature`——shim 和
GRUB 都过了，只是还不认识我们的证书。把 ISO 根目录的 `lyra.cer` 注册进 db
（或 `mokutil --import`）之后就不再出现。这是自建发行版绕不开的一步：没有
微软签发的自有 shim，内核签名只能让用户手动信任一次。

安装器仍然只写 BIOS/MBR，EFI-only 机器的硬盘安装是下一步。

## 1.0 修掉的

**硬件**——0.1 只认 QEMU 的三件设备，现在认真实机器的主流产线：

- AHCI / SATA 与 NVMe：0.1 只有 IDE（`ata_piix`），绝大多数 SATA 机器
  一块盘都看不到
- USB：xHCI 主机控制器与 `usbhid`，USB 键鼠和 U 盘能用
- 网卡：e1000 / e1000e / r8169 / 8139too / virtio-net
- X 的输入设备不再写死 `event1`/`event2`：`init` 用 `EVIOCGBIT` 问每个
  `/dev/input/event*` 是不是键盘、是不是指针，再写 `xorg.conf`
- framebuffer 支持 16 / 24 / 32 bpp，不只是 32
- `minimal` 的内核从单核无 ACPI 变成 SMP + ACPI + USB + AHCI + NVMe

**系统**：

- 登录页校验密码：首次启动设置，之后每次开机输入，sha256 存
  `/etc/lyra/shadow`，装到硬盘时随 `user.cpio.gz` 一起带过去
- DHCP：busybox `udhcpc` + 一个十行脚本，QEMU 里 5.9 秒拿到地址
- 终端显示中文：UTF-8 解码、双宽单元、4441 个 16×17 字形的独立字库
- 组件目录不再写死五个：索引里有什么就显示什么
- `https` 校验服务器证书（Mozilla 根证书，216 KB）；没有证书库时降级并说明
- GRUB 菜单显示 2 秒，带深色主题和 mark，不再是黑屏加隐藏菜单
- X 会话有出口也有入口：`F1` 退出、`F4` 安装、`X` 重新进入

## 这一版有什么

- **开机动画**：GRUB 菜单之后 1 秒黑屏，logo 上屏，0.42 秒静止，然后整页缩小左滑，露出登录页。
- **登录页**：头像、密码框、错误提示；首次启动是「设置密码」。
- **桌面**：系统信息卡片、底部 dock、指针（13×21 位图直写 scanout）。
- **X11 桌面**（latest / stable）：登录后进 X。窗口管理器 `wm/lyra-wm.c`
  是自己的代码，用同一套 `fb.c` / `font.c` / `icons.c` 往 XImage 上画。
- **动画**：dock 悬停放大（弹簧，会过冲），点图标时图标跳着等客户端起来，
  窗口从图标位置长成它该在的大小，最小化缩回 dock，绿灯 220 ms 推满屏幕。
- **终端**：自绘，ASCII + 少量 ANSI + 中文，`cat /etc/welcome.txt` 有惊喜。
- **组件目录**：按 `P`，nano / Lua / SQLite / TCC / dropbear，装了就能用。
- **GRUB 皮肤**：深色渐变、圆角 mark、`Lyra 1.0`，装到硬盘时跟着走，光盘和硬盘同一个菜单。
- **UEFI**：微软签名的 shim + Canonical 的 GRUB + 我们签的内核；Secure Boot
  注册一次证书即可通过。BIOS 仍然走 El Torito，同一张盘。
- **图形安装器**：按 `I`（framebuffer）或 `F4`（X 里），三步确认后写盘。
- **HTTPS**：`minimal` 自带 mbedTLS 客户端，`wget https://` 能拿到页面并验证证书。

## 怎么试

```bash
qemu-system-x86_64 -cdrom lyra-1.0-latest.iso -m 1024 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0
```

第一次进去会让你设密码。设完直接进 X 桌面。

想装到虚拟硬盘，加一块盘：

```bash
qemu-system-x86_64 -cdrom lyra-1.0-latest.iso -m 1024 -vga std \
  -drive file=disk.img,format=raw,if=ide
```

`F4` 进安装器，三步之后重启就是硬盘上的系统，密码也跟着过去了。

## 边界

**这些是已知的，不是 bug 报告里的意外：**

- 没有 udev：开机后插上的设备不认，要重启
- 没有无线、没有蓝牙、没有声卡、没有摄像头
- 没有合成器：窗口不能半透明，没有阴影
- 终端只有 GB2312 一级字，生僻字是空白；没有输入法
- X 里的 `xterm` 只有 ASCII 字体，中文只在 Lyra 自己的终端里成立
- 组件没有签名，只有 sha256
- live 会话不持久

## 从 0.1 升级

0.1 没有持久化，也没有用户数据，直接换盘。装过 0.1 的机器重装 1.0 即可；
第一次启动会要求设置密码。
