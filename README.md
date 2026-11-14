# Lweios

> 名义上是 weios，心里是 Linux。

同一个系统，四个分支。脸还是 weios 的——启动画面、4-bit 抗锯齿字库、终端手感；
心是 Linux 的——内核、驱动、网络栈、文件系统全部现成，一行内核代码都不用自己写。

| 分支 | 内核 | 产物 | 定位 |
|---|---|---|---|
| `latest` | Linux **7.3.4**-arch1-1 · Arch 预编译 | 21.5 MB ISO | 上游最新，新驱动新特性 |
| `stable` | Linux **6.18.63**-2-lts · Arch 预编译 | 20.6 MB ISO | LTS 长期支持，只收修复 |
| `minimal` | Linux **6.18.63** · 自建 tinyconfig | **5.2 MB** ISO | 最小可运行，单核无模块 |
| `record` | Linux **6.18.63** · 自建 32 位 | **1.40 MB** 软盘镜像 | 冲体积纪录，一张 1.44 MB 软盘 |

四个分支共用同一份 `src/`，差异全部收在 `variants/*.mk` 的几行变量里：
用哪个内核、e1000 是模块还是内建、编完整字库还是精简字库。

## 各分支分别怎么来的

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

**record** — 冲纪录的那一支，只优化一个数字：成品镜像的字节数。目标是塞进一张
1.44 MB 软盘，所以上面三支用的 ISO9660 和 GRUB 在这里全部不要，引导记录是手写的
512 字节。内核换成 32 位、去掉块设备层和整个 DRM，用户态不要 busybox。
细节在下一节。

## 体积构成

| | latest | stable | minimal | record |
|---|---|---|---|---|
| 内核 | 17.4 MB | 16.5 MB | 2.3 MB | 1.31 MB |
| init（静态，含字库和安装器） | 4.4 MB | 4.4 MB | 2.0 MB | 213 KB |
| initramfs.cpio.gz | 3.0 MB | 3.0 MB | 1.9 MB | 86 KB |
| 引导 | 146 KB（GRUB） | 146 KB | 146 KB | 1.6 KB（手写） |
| **成品** | **21.5 MB** | **20.6 MB** | **5.2 MB** | **1.40 MB** |

minimal 的 init 只有 2.0 MB，是因为字库用了精简档：去掉 24px 标题字库（1.6 MB），
正文从 GB2312 全集 7544 字收到一级 4536 字（0.8 MB），标题回落到 16px。
另外 GRUB 只装菜单真正用到的模块——不带 `unicode.pf2`（2.4 MB）、不带 EFI 镜像。

record 的 init 只剩 213 KB，是同一个道理走到底：字库不给"常用字"，只给
`src/*.c` 里真正出现过的 **233 个码点**，标题字号整个不要，`-Os` 加
`--gc-sections` 再砍掉 120 KB。

## record：一张软盘

目标写死在数字里：`1474560` 字节。所有决定都是从这个数字倒推的。

| 决定 | 省下 |
|---|---|
| 不做 ISO | 把 5.2 MB 的 minimal ISO 拆开算：2.3 MB 内核 + 1.9 MB initrd + 146 KB GRUB，剩下 **850 KB** 全是目录记录、El Torito 启动目录和 2 KB 扇区填充 |
| 不用 GRUB | `core.img` + 分区表 + ext2 至少要 300 KB；手写引导 **1,627 字节** |
| 32 位内核 | 同样的配置编译到长模式要多约 40% 的代码 |
| 去掉块设备层 | 这块盘不从硬盘启动、initramfs 编译进内核，ATA/SCSI/ext4/ISO9660 全不要 |
| 去掉 DRM | 整个 DRM 换成几十 KB 的 `FB_VESA`，直接映射 `0xFD000000` 改显存 |
| 不要 busybox | 2.1 MB 的 applet 集合里这个系统只用四个，shell 写成 init 里一个函数 |

成品长这样，一共 **2,862 个扇区**，软盘有 2,880 个：

| LBA | 内容 | 大小 |
|---|---|---|
| 0 | `stage1`：512 字节 MBR，读 8 个扇区到 `8000:0000` 然后跳过去 | 512 B |
| 1–8 | `stage2`：开 A20、问几何、搬内核、改 `boot_params`、跳 setup | 1,115 B |
| 9–2689 | `bzImage` 原文，一个字节没动 | 1,340 KB |
| 2690–2861 | `initramfs.cpio.gz` | 86 KB |
| 2862–2879 | 空 | 9 KB |

`stage2` 干的事，按顺序：

1. `INT 13h AH=08` 问软驱几何——这块盘 QEMU 报 **36 扇区/道**，不是教科书的 18
2. 开 A20：`int 15h/2401` → 端口 `0x92` → KBC，三步都试，最后读回验证
3. 进 unreal mode（4 GB 段限长），把内核按 32 KB 一段从 `0x10000` 抬到 `0x100000`
4. initrd 直接落在 `0x4000000`，避开内核 16 MB 的解压区
5. 填 `boot_params`：`type_of_loader=0xFF`、`vid_mode=0x318`、cmdline 指针、`ramdisk_image/size`
6. `DS=0x9000`，`jmp 0x9000:0x0200`

### 五个坑

这几个都是"内核一行代码没错，是你少写了一行"的那种：

- **`rep movsd` 只拷了 64 KB**。加了操作数前缀 `0x66` 仍然是 16 位**地址**尺寸，
  EDI 一到 `0x10000` 就回绕。必须显式加 `a32`（`F3 66 67 A5`）。
- **CHS 换算写死了 18 扇区/道**，读出来的是双倍偏移的垃圾。改成先 `AH=08` 问。
- **跳 setup 前 DS 必须指向 `0x9000`**。setup 的第一条指令是 `mov ax, ds`，
  它拿 DS 当自己的段基址用——DS 还是加载器的 `0x8000` 就直接崩。
- **`hdr.type_of_loader == 0` 时内核假装没看见 initrd**，`reserve_initrd()`
  直接返回，然后 panic 在"找不到 init"。写 `0xFF` 就好。
- **`vid_mode` 要自己填**。cmdline 上的 `vga=0x318` 是给 bootloader 看的，
  内核不会去解析它；`hdr.vid_mode` 是 0 就老老实实给你文本模式。

还有一个是内存布局的坑：SeaBIOS 的 scratch 区在 `0x8000` 段，加载器原来放在
`0x7E00`，跑到一半被 BIOS 自己覆盖掉，GDT 和变量全成了乱码。整个加载器挪到
`8000:0000`（线性 `0x80000`）之后才稳。

### 和软盘时代比

| | tomsrtbt 2.0.103 | Lweios record |
|---|---|---|
| 镜像 | 1.72 MB | **1.40 MB** |
| 装进 1.44 MB 软盘 | 装不下 | 装得下，还剩 9 KB |
| 内核 | 2.2 时代 | **6.18.63**（2026 年 11 月编的） |
| 画面 | 80×25 文本 | 1024×768 图形，4-bit 抗锯齿字 |
| 用户态 | busybox 0.60 那一代 | 自建 init + 内建 shell |

说句公道话：它**不是**史上最小的可启动 Linux——一个只打印 hello 的 initramfs
几百 KB 就能起来，内核本身也能再砍。它是在"还能算个系统"的前提下最小的那个：
图形、shell、TCP/IP、2026 年的内核，一样不少，一共 1.40 MB。

## 构建

仓库里四个 git 分支，切过去直接 `make iso` 就是对应版本——record 那个分支的默认
变体就是它自己，产物是 `.img` 不是 `.iso`：

```bash
git checkout latest    && make iso            # -> lweios-latest.iso
git checkout stable    && make iso            # -> lweios-stable.iso
git checkout minimal   && make iso            # -> lweios-minimal.iso
git checkout record    && make iso            # -> lweios-record.img
```

也可以不切分支，用变量指定：

```bash
make VARIANT=minimal iso
```

首次构建需要准备内核（`vendor/` 不进 git）：

```bash
tools/fetch-kernels.sh                 # 下载 latest / stable 的 Arch 内核包
KSRC=/path/to/linux-6.18.63 tools/build-kernel.sh          # 编 minimal 内核
KSRC=/path/to/linux-6.18.63 tools/build-kernel-record.sh   # 编 record 的 32 位内核
```

`fetch-kernels.sh` 从清华镜像拉 `linux-7.3.4.arch1-1` 和 `linux-lts-6.18.63-2`
两个包，只取 `vmlinuz` 和 `e1000.ko.zst`。

record 默认走手写加载器（`BOOT=raw`）。想验证"是加载器省下的空间"而不是别的，
可以编一个 GRUB 版对照组，同一个内核、同一个 initramfs，只换引导方式：

```bash
BOOT=grub make VARIANT=record iso      # -> 2,260,992 字节 = 153% 软盘
```

## 运行

```bash
tools/run.sh            # 默认分支，有窗口
tools/run.sh minimal    # 指定分支
```

record 是 32 位、不是光盘，走另一个入口：

```bash
tools/run-record.sh                 # 当软盘启动（-drive if=floppy -boot a）
BOOT=grub tools/run-record.sh       # 对照组，当硬盘启动
```

等价的手动启动：

```bash
qemu-system-x86_64 -cdrom lweios-minimal.iso -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0

qemu-system-i386 -drive file=lweios-record.img,format=raw,if=floppy,index=0 \
  -boot a -m 256 -vga std -netdev user,id=n0 -device e1000,netdev=n0
```

启动后按 **I** 安装到硬盘，按其他键进入终端。`uname -a` 会告诉你真正的心是谁。
record 没有安装器（一张软盘装不下硬盘），按任意键直接进终端。

## 安装到硬盘

> 这一节只适用于 `latest` / `stable` / `minimal` 三个光盘分支。`record` 的内核
> 没有块设备层，装不了硬盘，它就是个"插上软盘就能用"的系统。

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
latest   lweios:/# uname -a
         Linux lweios 7.3.4-arch1-1 #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:02:39 +0000 x86_64 GNU/Linux

stable   lweios:/# uname -a
         Linux lweios 6.18.63-2-lts #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:03:11 +0000 x86_64 GNU/Linux

minimal  lweios:/# uname -a
         Linux lweios 6.18.63 #1 Fri Nov 13 19:42:45 CST 2026 x86_64 GNU/Linux

record   lweios:~# uname
         Linux 6.18.63 i686 #9 Sat Nov 14 10:50:03 CST 2026
```

三个光盘分支的网络都实测过：`ping -c 2 10.0.2.2` 收到 2/2 回复，`nslookup example.com`
解析出 IPv4 与 IPv6 地址。minimal 用的是内建 e1000，不加载任何模块。

三个光盘分支都跑完了完整安装，装好的盘拔掉光盘能自己起来（内核分别是 7.3.4-arch1-1、
6.18.63-2-lts、6.18.63）。

record 没有 `ping`（那要 socket 加原始套接字，一张软盘上不值），但网卡是真通的。
没有 busybox 就没有 `ip` 命令可以 shell 出去，`init.c` 直接用 `SIOCSIFADDR`／
`SIOCSIFNETMASK`／`SIOCSIFFLAGS`／`SIOCADDRT` 这几个 ioctl 配地址和路由，
配完的路由表是这样的：

```
lweios:~# cat /proc/net/route
Iface  Destination  Gateway   Flags  ...  Mask
eth0   00000000     0202000A  0003   ...  00000000     <- 默认路由，网关 10.0.2.2
eth0   0002000A     00000000  0001   ...  00FFFFFF     <- 10.0.2.0/24 直连
lweios:~# cat /proc/net/dev
eth0:  220  2  ... |  2  672  8  ...                     <- 收了 2 个包，发了 8 个
```

RX 那两个包是 QEMU user net 那边过来的广播，TX 那八个多半是网卡自己发的 ARP——
总之它在真的收发、真的 DMA，不只是 probe 成功。

软盘路径也验过：镜像挂成 `-drive if=floppy`（QEMU 模拟的 i8272 控制器，
不是 virtio 块设备），BIOS 用 `INT 13h` 一个扇区一个扇区地读，串口上依次打出
`A B 1 2 3 4 5 6` 六个阶段标记。

截图在 `shots/`：分支开机页 `latest.png`、`stable.png`、`minimal.png`、`record.png`，
record 的终端 `record-shell.png` 和网络 `record-net.png`，标题区特写 `logo-closeup.png`，
安装器的四步 `install-pick.png`、`install-confirm.png`、`install-progress.png`、
`install-done.png`，装好后从硬盘启动的 `install-boot.png`，网络实测 `minimal-net.png`，
以及 GRUB 菜单 `grub-latest.png` 等三张。

## 一个踩过的坑

`simpledrm`（内核的通用显示驱动）给用户态的是一个**影子缓冲**：
`mmap(/dev/fb0)` 之后直接写像素，数据只会停在内存里，扫描输出永远是黑的。
必须再发一次 `FBIOPAN_DISPLAY`，让 fbdev 的 damage helper 把影子 blit 到真实显存。
`src/fb.c` 的 `fb_flush()` 最后一行就是这件事。

另外 `CONFIG_STRICT_DEVMEM` 会拒绝 `mmap(/dev/mem, 0xfd000000)`，
所以"直接映射显存"这条捷径在发行版内核上走不通。minimal 内核虽然是自己编的，
但这段代码四个分支共用，没有走另一条路。record 用的是 `FB_VESA`，
vesafb 直接映射真显存，没有影子缓冲，`FBIOPAN_DISPLAY` 在那儿是个空操作。

## 已知限制

- 从光盘跑时 initramfs 全在内存里，重启即还原；装到硬盘后才有持久化
- 网络是固定 IP（QEMU user net），没有跑 DHCP 客户端
- 只支持 32bpp framebuffer
- 终端只处理 ASCII 和少量 ANSI 序列，中文不显示
- `minimal` 是单核、无 ACPI、无模块：换硬件要重编内核
- `latest` / `stable` 的 e1000 模块只认 Intel 82540EM（QEMU `-device e1000`）
- `record` 只能当软盘（或 U 盘）引导，没有安装器、没有块设备层、没有持久化；
  镜像尾部 9 KB 是空的，再往里塞东西就得先动内核

## 目录

```
lweios/
├── src/                init（PID 1）、安装器、终端、fb、字体、图标、内建 shell
├── variants/           四个分支的变量：内核、字体档、产物名
├── boot/
│   ├── grub/           grub.cfg 模板（@TITLE@ 由构建替换）
│   ├── stage1.asm      record 的 512 字节 MBR
│   └── stage2.asm      record 的第二级加载器（A20 / CHS / 搬内核 / boot_params）
├── vendor/             预编译内核与模块（fetch-kernels.sh 获取，record 自己编）
│   ├── latest/         vmlinuz + e1000.ko（7.3.4）
│   ├── stable/         vmlinuz + e1000.ko（6.18.63-lts）
│   ├── minimal/        bzImage（自建）
│   └── record/         bzImage（自建，32 位，无块设备层）
├── tools/              build.sh / build-kernel.sh / fetch-kernels.sh / run.sh / shot.sh
│                       build-record.sh / build-kernel-record.sh / run-record.sh
│                       build.sh 还会用 grub-mkimage 生成安装器要写的 core.img
├── shots/              实测截图
├── lweios-*.iso        三个分支的可启动光盘
└── lweios-record.img   record 分支的软盘镜像（1.40 MB）
```

