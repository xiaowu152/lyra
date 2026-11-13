# Lweios

> 名义上是 weios，心里是 Linux。

同一个系统，三个分支。脸还是 weios 的——启动画面、4-bit 抗锯齿字库、终端手感；
心是 Linux 的——内核、驱动、网络栈、文件系统全部现成，一行内核代码都不用自己写。

| 分支 | 内核 | ISO | 定位 |
|---|---|---|---|
| `latest` | Linux **7.3.4**-arch1-1 · Arch 预编译 | 21.2 MB | 上游最新，新驱动新特性 |
| `stable` | Linux **6.18.63**-2-lts · Arch 预编译 | 20.3 MB | LTS 长期支持，只收修复 |
| `minimal` | Linux **6.18.63** · 自建 tinyconfig | **4.7 MB** | 最小可运行，单核无模块 |

三个分支共用同一份 `src/`，差异全部收在 `variants/*.mk` 的几行变量里：
用哪个内核、e1000 是模块还是内建、编完整字库还是精简字库。

## 三个分支分别怎么来的

**latest** — 从 Arch 官方仓库拿 `linux` 包，`vmlinuz` 和 `e1000.ko` 原样塞进 ISO。
不 patch、不重编、不签名，`uname -a` 里就是 Arch 自己的编译时间。

**stable** — 同样的做法，换 `linux-lts` 包。6.18 是 LTS 线，只进安全修复和回归修复。

**minimal** — 唯一一个自己编内核的分支，因为发行版内核为"所有硬件"设计，17 MB 起步。
`tools/build-kernel.sh` 从 `make tinyconfig` 开始，只打开这些：

| 类别 | 打开的东西 |
|---|---|
| 显示 | `DRM` + `DRM_SIMPLEDRM` + `DRM_FBDEV_EMULATION` + `FRAMEBUFFER_CONSOLE` + `FONT_8x16` |
| 输入 | `SERIO_I8042` + `KEYBOARD_ATKBD` + `INPUT_EVDEV` |
| 网络 | `NET` + `INET` + `PACKET` + `E1000`（内建，不是模块） |
| 文件系统 | `DEVTMPFS` + `DEVTMPFS_MOUNT` + `PROC_FS` + `SYSFS` + `TMPFS` |
| 启动 | `BLK_DEV_INITRD` + `RD_GZIP` + `BINFMT_ELF` + `BINFMT_SCRIPT` |
| 进程 | `UNIX98_PTYS` + `FUTEX` + `EPOLL` + `SIGNALFD` + `TIMERFD` + `EVENTFD` |
| 时间 | `RTC_CLASS` + `RTC_DRV_CMOS` |

关掉的：ACPI、SMP、模块、cgroups、命名空间、审计、SELinux、声音、USB、swap、
ext4/btrfs/xfs、绝大多数网卡驱动和文件系统。XZ 压缩，`CC_OPTIMIZE_FOR_SIZE`。

结果：**1.9 MB**，比发行版内核小 9 倍，`-j32` 两分半编完。

## 体积构成

| | latest | stable | minimal |
|---|---|---|---|
| 内核 | 17.4 MB | 16.5 MB | 1.9 MB |
| init（静态，含字库） | 4.3 MB | 4.3 MB | 2.0 MB |
| initramfs.cpio.gz | 2.9 MB | 2.9 MB | 1.9 MB |
| **ISO** | **21.2 MB** | **20.3 MB** | **4.7 MB** |

minimal 的 init 只有 2.0 MB，是因为字库用了精简档：去掉 24px 标题字库（1.6 MB），
正文从 GB2312 全集 7544 字收到一级 4536 字（0.8 MB），标题回落到 16px。
另外 GRUB 只装菜单真正用到的模块——不带 `unicode.pf2`（2.4 MB）、不带 EFI 镜像。

## 构建

仓库里三个 git 分支，切过去直接 `make iso` 就是对应版本：

```bash
git checkout latest    && make iso     # -> lweios-latest.iso
git checkout stable    && make iso     # -> lweios-stable.iso
git checkout minimal   && make iso     # -> lweios-minimal.iso
```

也可以不切分支，用变量指定：

```bash
make VARIANT=minimal iso
```

首次构建需要准备内核（`vendor/` 不进 git）：

```bash
tools/fetch-kernels.sh                 # 下载 latest / stable 的 Arch 内核包
KSRC=/path/to/linux-6.18.63 tools/build-kernel.sh   # 编 minimal 内核
```

`fetch-kernels.sh` 从清华镜像拉 `linux-7.3.4.arch1-1` 和 `linux-lts-6.18.63-2`
两个包，只取 `vmlinuz` 和 `e1000.ko.zst`。

## 运行

```bash
tools/run.sh            # 默认分支，有窗口
tools/run.sh minimal    # 指定分支
```

等价的手动启动：

```bash
qemu-system-x86_64 -cdrom lweios-minimal.iso -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0
```

启动后**按任意键**进入终端。`uname -a` 会告诉你真正的心是谁。

## 实测

```
latest  lweios:/# uname -a
        Linux lweios 7.3.4-arch1-1 #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:02:39 +0000 x86_64 GNU/Linux

stable  lweios:/# uname -a
        Linux lweios 6.18.63-2-lts #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:03:11 +0000 x86_64 GNU/Linux

minimal lweios:/# uname -a
        Linux lweios 6.18.63 #1 Fri Nov 13 19:42:45 CST 2026 x86_64 GNU/Linux
```

三个分支的网络都实测过：`ping -c 2 10.0.2.2` 收到 2/2 回复，`nslookup example.com`
解析出 IPv4 与 IPv6 地址。minimal 用的是内建 e1000，不加载任何模块。

截图在 `shots/`：三个分支的开机页 `latest.png`、`stable.png`、`minimal.png`，标题区特写
`logo-closeup.png`，网络实测 `minimal-net.png`，以及开机时的 GRUB 菜单
`grub-latest.png`、`grub-stable.png`、`grub-minimal.png`。

## 一个踩过的坑

`simpledrm`（内核的通用显示驱动）给用户态的是一个**影子缓冲**：
`mmap(/dev/fb0)` 之后直接写像素，数据只会停在内存里，扫描输出永远是黑的。
必须再发一次 `FBIOPAN_DISPLAY`，让 fbdev 的 damage helper 把影子 blit 到真实显存。
`src/fb.c` 的 `fb_flush()` 最后一行就是这件事。

另外 `CONFIG_STRICT_DEVMEM` 会拒绝 `mmap(/dev/mem, 0xfd000000)`，
所以"直接映射显存"这条捷径在发行版内核上走不通。minimal 内核虽然是自己编的，
但这段代码三个分支共用，没有走另一条路。

## 已知限制

- initramfs 全在内存里，重启即还原，没有持久化存储
- 网络是固定 IP（QEMU user net），没有跑 DHCP 客户端
- 只支持 32bpp framebuffer
- 终端只处理 ASCII 和少量 ANSI 序列，中文不显示
- `minimal` 是单核、无 ACPI、无模块：换硬件要重编内核
- `latest` / `stable` 的 e1000 模块只认 Intel 82540EM（QEMU `-device e1000`）

## 目录

```
lweios/
├── src/                init（PID 1）、终端、fb、字体、图标
├── variants/           三个分支的变量：内核、字体档、ISO 名
├── boot/grub/          grub.cfg 模板（@TITLE@ 由构建替换）
├── vendor/             预编译内核与模块（fetch-kernels.sh 获取）
│   ├── latest/         vmlinuz + e1000.ko（7.3.4）
│   ├── stable/         vmlinuz + e1000.ko（6.18.63-lts）
│   └── minimal/        bzImage（自建）
├── tools/              build.sh / build-kernel.sh / fetch-kernels.sh / run.sh / shot.sh
├── shots/              实测截图
└── lweios-*.iso        三个分支的可启动镜像
```
