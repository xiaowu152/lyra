# Lyra 0.1

第一个公开版本。一个能启动、能装、能用的 Linux 桌面实验。

它不是一个可以日常使用的发行版——驱动只覆盖 QEMU 的虚拟硬件，网络是固定 IP。
把它当成一个「从加电到桌面全部自己画出来」的作品来看，会更准确。

## 下载

| 镜像 | 内核 | 大小 | 适合 |
|---|---|---|---|
| `lyra-0.1-latest.iso` | Linux 7.3.4-arch1-1 | 41.4 MB | 上游最新内核 + X11 桌面 |
| `lyra-0.1-stable.iso` | Linux 6.18.63-2-lts | 40.5 MB | LTS，只收修复 + X11 桌面 |
| `lyra-0.1-minimal.iso` | Linux 6.18.63（自建 tinyconfig） | 7.7 MB | 最小，没有 X，纯自绘桌面 |

校验和见 `SHA256SUMS`，用 `sha256sum -c SHA256SUMS` 验证。

## 这一版有什么

- **开机动画**：1 秒黑屏，logo 上屏，0.42 秒静止，然后整页缩小左滑，露出登录页。
  全程没有一行内核日志，`quiet loglevel=3` 把它们赶进 kmsg 和串口。
- **登录页**：不校验密码，回车即进。它存在的意义是把「开机」和「用系统」分开。
- **桌面**：系统信息卡片、底部 dock、指针（13×21 位图直写 scanout，不进背缓冲）。
- **X11 桌面**（latest / stable）：登录后进 X。窗口管理器 `wm/lyra-wm.c` 是 Lyra
  自己的代码，用同一套 `fb.c` / `font.c` / `icons.c` 往 XImage 上画，所以标题栏、
  圆角、三盏灯全是原来的像素，X 只负责送帧和收事件。xterm 能跑，也就意味着
  其它 X 程序能跑。
- **动画**：dock 悬停放大（弹簧，会过冲），点图标时图标上下跳着等客户端起来，
  窗口从图标位置长成它该在的大小，最小化缩回 dock，绿灯 220 ms 推满屏幕。
- **终端**：自绘，ASCII + 少量 ANSI，`uname -a` 会告诉你真正的心是谁。
- **组件目录**：按 `P`，五个组件（nano / Lua / SQLite / TCC / dropbear），
  装了就能用，全部 musl 静态链接。
- **图形安装器**：按 `I`，三步确认后写盘。典型 / 便携 / 袖珍三种装法，
  组件解成第二个 initramfs，GRUB 一次加载两个。
- **HTTPS**：`minimal` 自带一个 mbedTLS 客户端，`wget https://` 能拿到页面。

## 怎么试

```bash
qemu-system-x86_64 -cdrom lyra-0.1-latest.iso -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0
```

进系统后：按 `I` 安装到硬盘，按 `P` 打开组件目录，其他键进终端。
想装到虚拟硬盘，加一块盘：

```bash
qemu-system-x86_64 -cdrom lyra-0.1-latest.iso -m 512 -vga std \
  -drive file=disk.img,format=raw,if=ide
```

## 边界

**这些是已知的，不是 bug 报告里的意外：**

- 磁盘只认 IDE/PIIX，没有 AHCI、没有 NVMe——真实 SATA/NVMe 机器看不到硬盘
- 输入只认 PS/2，没有 USB HID——USB 键鼠不动
- 网卡只有 e1000（Intel 82540EM），网络固定 IP `10.0.2.15`，没有 DHCP
- X 只在 latest / stable；`minimal` 登录后直接是 framebuffer 桌面
- X 的输入设备写死在 `/etc/X11/xorg.conf`（`event1` / `event2`）：没有 udev
- 没有合成器：窗口不能半透明，也没有阴影
- 登录页不校验密码；没有用户系统
- 终端不显示中文；只支持 32bpp framebuffer

完整清单在 README 的「已知限制」。

## 许可

Lyra 自己的代码是 MIT。ISO 里打包的 Linux 内核（GPL-2.0）、BusyBox（GPL-2.0）、
GRUB（GPL-3.0）、mbedTLS（Apache-2.0）以及五个组件各有各的许可证，
版本与源码地址列在 `THIRD-PARTY.md`。
