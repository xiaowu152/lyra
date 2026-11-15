# Lweios

> 名义上是 weios，心里是 Linux。

同一个系统，三个分支。脸还是 weios 的——启动画面、4-bit 抗锯齿字库、终端手感；
心是 Linux 的——内核、驱动、网络栈、文件系统全部现成，一行内核代码都不用自己写。

| 分支 | 内核 | ISO | 定位 |
|---|---|---|---|
| `latest` | Linux **7.3.4**-arch1-1 · Arch 预编译 | 21.5 MB | 上游最新，新驱动新特性 |
| `stable` | Linux **6.18.63**-2-lts · Arch 预编译 | 20.6 MB | LTS 长期支持，只收修复 |
| `minimal` | Linux **6.18.63** · 自建 tinyconfig | **6.0 MB** | 最小可运行，图形 + HTTPS，单核无模块 |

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
| 文件系统 | `DEVTMPFS` + `PROC_FS` + `SYSFS` + `TMPFS` + `EXT4_FS` + `ISO9660_FS` |
| 存储 | `BLOCK` + `SCSI` + `BLK_DEV_SD` + `ATA` + `ATA_PIIX` + `BLK_DEV_SR` + `MSDOS_PARTITION` |
| 启动 | `BLK_DEV_INITRD` + `RD_GZIP` + `BINFMT_ELF` + `BINFMT_SCRIPT` |
| 进程 | `UNIX98_PTYS` + `FUTEX` + `EPOLL` + `SIGNALFD` + `TIMERFD` + `EVENTFD` |
| 时间 | `RTC_CLASS` + `RTC_DRV_CMOS` |

关掉的：ACPI、SMP、模块、cgroups、命名空间、审计、SELinux、声音、USB、swap、
btrfs/xfs、绝大多数网卡驱动和文件系统。XZ 压缩，`CC_OPTIMIZE_FOR_SIZE`。

结果：**2.3 MB**，比发行版内核小 7 倍，`-j32` 两分半编完。安装器要读写硬盘，
所以这一版比原先多了块设备栈（SCSI/ATA/ext2/iso9660），代价约 0.4 MB。

## 体积构成

| | latest | stable | minimal |
|---|---|---|---|
| 内核 | 17.4 MB | 16.5 MB | 2.3 MB |
| init（静态，含字库和安装器） | 4.4 MB | 4.4 MB | 2.0 MB |
| HTTPS 客户端（mbedTLS，静态） | – | – | 1.6 MB |
| initramfs.cpio.gz | 3.0 MB | 3.0 MB | 2.7 MB |
| 安装器要写的 GRUB 组件 | 146 KB | 146 KB | 146 KB |
| **ISO** | **21.5 MB** | **20.6 MB** | **6.0 MB** |

minimal 的 init 只有 2.0 MB，是因为字库用了精简档：去掉 24px 标题字库（1.6 MB），
正文从 GB2312 全集 7544 字收到一级 4536 字（0.8 MB），标题回落到 16px。
多出来的 1.6 MB 是 HTTPS：busybox 1.36 的 TLS 只到 TLS 1.2，而且它那条 ECDHE/X25519
路径跟现在的服务器握不上手（对端直接回 `alert 20: bad_record_mac`），所以 `https://`
交给 `src/https.c`——自己写 DNS、mbedTLS 做握手，1.6 MB，比静态 OpenSSL 的 6.2 MB 小。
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
sudo apt install libmbedtls-dev        # minimal 的 HTTPS 客户端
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

启动后按 **I** 安装到硬盘，按其他键进入终端。`uname -a` 会告诉你真正的心是谁。

## 安装到硬盘

ISO 里带图形安装器，启动页按 **I** 进入。不依赖 grub-install、不依赖包管理器，
也不联网——所有东西都在盘上。

| 步骤 | 做什么 |
|---|---|
| 1 选择磁盘 | 扫 `/sys/block` 下的 `sd*`/`vd*`，显示容量，↑↓ 选择 |
| 2 确认 | 列出分区方案（MBR · 单分区 ext2 · 1 MiB 对齐）、引导方式、预计占用 |
| 3 安装 | 五步，各有状态点和进度条：写引导记录 → 建 ext2 → 拷内核 → 拷 initramfs → 写配置 |
| 4 完成 | Enter 重启，或 Esc 继续用光盘系统 |

写到盘上的东西：

| 位置 | 内容 |
|---|---|
| LBA 0 | GRUB `boot.img`（前 446 字节）+ 自己拼的 MBR 分区表 |
| LBA 1..284 | `core.img`，内嵌 `biosdisk/part_msdos/ext2/normal/linux/all_video`，prefix 固定 `(hd0,msdos1)/boot/grub` |
| LBA 2048.. | ext2 分区，装 `/boot/vmlinuz`、`/boot/initramfs.cpio.gz`、`/boot/grub/grub.cfg` |

`core.img` 是构建时 `grub-mkimage` 生成的，模块全内嵌——装好的盘上没有
`/boot/grub/i386-pc` 目录，只有一个配置文件，所以运行时不能再加载模块。
`boot.img` 里只需要 `kernel_sector = 1`（默认值），core.img 连续写在 LBA 1 就能启动。

虚拟机里要给它一块盘：

```bash
qemu-system-x86_64 -cdrom lweios-latest.iso -m 512 -vga std \
  -drive file=disk.img,format=raw,if=ide
```

Arch 内核把 `ata_piix`（IDE 控制器）、`cdrom`、`sr_mod`、`isofs` 都做成了模块，
initramfs 里带了这四个 `.ko`，启动时按顺序 `finit_module`，否则既看不到硬盘也读不了光盘。
minimal 分支把它们全编进内核，不加载任何模块。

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

minimal 的 HTTPS 是端到端验过的，不是"驱动 probe 成功"那种：

```
minimal lweios:/# wget -O /tmp/a https://example.com
                TLS TLSv1.2, TLS-ECDHE-ECDSA-WITH-CHACHA20-POLY1305-SHA256
                saved 928 bytes
minimal lweios:/# head -c 15 /tmp/a
                HTTP/1.1 200 OK
```

`https://` 走 `src/https.c`，`http://` 仍然走 busybox，由 `/etc/profile` 里的一个
函数分流——ash 里函数优先于 applet，所以 `wget` 这个名字不用改。

三个分支都跑完了完整安装，装好的盘拔掉光盘能自己起来（内核分别是 7.3.4-arch1-1、
6.18.63-2-lts、6.18.63）。

截图在 `shots/`：三个分支的开机页 `latest.png`、`stable.png`、`minimal.png`，标题区特写
`logo-closeup.png`，安装器的四步 `install-pick.png`、`install-confirm.png`、
`install-progress.png`、`install-done.png`，装好后从硬盘启动的 `install-boot.png`，
网络实测 `minimal-net.png`，HTTPS 实测 `minimal-https.png`，以及 GRUB 菜单
`grub-latest.png` 等三张。

## 一个踩过的坑

`simpledrm`（内核的通用显示驱动）给用户态的是一个**影子缓冲**：
`mmap(/dev/fb0)` 之后直接写像素，数据只会停在内存里，扫描输出永远是黑的。
必须再发一次 `FBIOPAN_DISPLAY`，让 fbdev 的 damage helper 把影子 blit 到真实显存。
`src/fb.c` 的 `fb_flush()` 最后一行就是这件事。

另外 `CONFIG_STRICT_DEVMEM` 会拒绝 `mmap(/dev/mem, 0xfd000000)`，
所以"直接映射显存"这条捷径在发行版内核上走不通。minimal 内核虽然是自己编的，
但这段代码三个分支共用，没有走另一条路。

## 已知限制

- 从光盘跑时 initramfs 全在内存里，重启即还原；装到硬盘后才有持久化
- 网络是固定 IP（QEMU user net），没有跑 DHCP 客户端
- 只支持 32bpp framebuffer
- 终端只处理 ASCII 和少量 ANSI 序列，中文不显示
- `minimal` 是单核、无 ACPI、无模块：换硬件要重编内核
- `minimal` 的 HTTPS 不校验证书：没有 CA store，和 busybox 的取舍一样；也没有浏览器，
  `wget` 能拿到 https 页面，但"用浏览器上网"要求另一套东西
- `latest` / `stable` 的 e1000 模块只认 Intel 82540EM（QEMU `-device e1000`）

## 目录

```
lweios/
├── src/                init（PID 1）、安装器、终端、fb、字体、图标
├── variants/           三个分支的变量：内核、字体档、ISO 名
├── boot/grub/          grub.cfg 模板（@TITLE@ 由构建替换）
├── vendor/             预编译内核与模块（fetch-kernels.sh 获取）
│   ├── latest/         vmlinuz + e1000.ko（7.3.4）
│   ├── stable/         vmlinuz + e1000.ko（6.18.63-lts）
│   └── minimal/        bzImage（自建）
├── tools/              build.sh / build-kernel.sh / fetch-kernels.sh / run.sh / shot.sh
│                       build.sh 还会用 grub-mkimage 生成安装器要写的 core.img
├── shots/              实测截图
└── lweios-*.iso        三个分支的可启动镜像
```
