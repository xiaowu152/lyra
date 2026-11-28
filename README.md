# Lyra

> **0.1 预览版** · 2026-11-28
>
> 第一个公开版本，只在 QEMU 里验证过。驱动只覆盖 QEMU 的 e1000 网卡、IDE 磁盘
> 和 PS/2 输入，网络是固定 IP、没有 DHCP——装到真实硬件上大概率看不到磁盘、
> 键鼠不动。定位是「能启动、能装、能用的实验」，不是日常可用的发行版。
> 具体边界见[已知限制](#已知限制)。

同一个系统，三个分支。脸是自己的——启动画面、4-bit 抗锯齿字库、终端手感，都是自绘的；
心是 Linux 的——内核、驱动、网络栈、文件系统全部现成，一行内核代码都不用自己写。

| 分支 | 内核 | ISO | 定位 |
|---|---|---|---|
| `latest` | Linux **7.3.4**-arch1-1 · Arch 预编译 | 41.4 MB | 上游最新 + X11 桌面 |
| `stable` | Linux **6.18.63**-2-lts · Arch 预编译 | 40.5 MB | LTS 长期支持 + X11 桌面 |
| `minimal` | Linux **6.18.63** · 自建 tinyconfig | **7.7 MB** | 没有 X，纯自绘桌面 |

三个分支共用同一份 `src/`，差异全部收在 `variants/*.mk` 的几行变量里：
用哪个内核、e1000 是模块还是内建、编完整字库还是精简字库。

## 现在的优先级：体验

从 2026-11-15 起，Lyra 不再追体积纪录。`record` 分支留在归档里，主线只做一件事：
**让它好用**。镜像小、开机快是设计收敛的结果，不是 KPI——为了一个好用的系统，
该装的东西就装，该花的内存就花。

`minimal` 因此从"最小可运行"变成"自带桌面的系统本体"：启动页、终端、安装器、
HTTPS 客户端，加上下面这套组件机制。7.7 MB 的 ISO 里系统本体只占 6 MB，
剩下 1.7 MB 是可选组件的仓库。

## 开机这一秒

按下电源之后，屏幕上不该出现任何一行字。Lyra 的顺序是这样：

| 阶段 | 时间 | 屏幕上 |
|---|---|---|
| GRUB 静默等待 | 1 s | 黑；按住 Shift 才出菜单 |
| 内核启动 | 1.1 s | 黑（`quiet loglevel=3`，日志只进 kmsg 和串口） |
| logo | 1.1 s 起 | 先出 logo，再去找磁盘、配网卡 |
| 停顿 | 0.42 s | 只有 logo；没有进度条，也没有字 |
| 缩小、左滑 | 0.56 s | 整页缩成一张小卡，滑出左边，露出登录页 |
| 登录页 | 2.5 s（内核计时） | 头像、密码框、回车 |

开机页上只有 mark，没有产品名、没有分支名、没有进度条。进度条是诚实的，但它
也在告诉用户"这件事需要等"——而磁盘探测本来就在 logo 后面跑，用户不需要知道。
一个静止的 logo 读完是"已经到了"，一条爬动的线读完是"还没好"。

`blit_scaled()` 对每个目标像素取源像素块的均值，所以 1024 宽的一页缩到 120
宽仍然像一页纸，而不是马赛克。动画 30 fps，最后 40% 才开始淡出——先变小，
再消失，不是直接透明掉。

登录页不校验密码，回车就进。这一版还没有用户系统，它存在的意义是把"开机"
和"用系统"分成两件事；真要密码，得先有 `/etc/shadow` 和一套 PAM 之类的东西，
那是另一个量级的工程。

从加电到能敲键盘，QEMU 里大约 4 秒：固件和 GRUB 占了两秒，内核一秒，剩下的
就是这段动画。

录屏在 `shots/boot.mp4`：1024×768、60 fps、4.35 秒、没有声音。它比看起来难拍——
QEMU 每 `screendump` 一帧都会让 vCPU 停一下，可客户机的时钟不会停，于是 0.56 秒
的转场在画面里只剩 0.2 秒，而且越到后面跳得越厉害。最后的拍法是：让 ISO 用 8 倍
慢速跑一遍转场，再按画面本身（标志的面积和质心，都是单调的）把这些帧均匀放回
0.56 秒的时间轴；打密码、变黑、进桌面这几段同样按画面内容对齐，因为录屏的时间戳
本身也会漂。
片子里每一帧都是系统真实画出来的，只是采样比实机更密。

## 鼠标

没有 X，也没有合成器：指针是 13×21 的位图，直接写进 scanout。它从不进入背缓冲，
所以移动指针的代价是两次小矩形拷贝——一次把旧位置擦回背景，一次画新位置——而不
是重绘整页。

PS/2 这条路在两个地方不一样。自建的 minimal 内核把 i8042 和 psmouse 都编进去了，
开箱即有。Arch 的内核只把 i8042 编进去，psmouse 是模块，所以 ISO 里必须带上
`psmouse.ko`；少了这一个文件，端口在、设备不在，看起来就像"系统不支持鼠标"。

配这个模块时踩到一个坑：`finit_module()` 返回 0 不代表设备已经出现。驱动注册成
功，probe 还要几百毫秒，`/dev/input/event*` 才会多出一个节点。第一版只 `usleep`
了 120 ms，结果每次开机都判成"没有鼠标"。现在改成每 80 ms 扫一次，最多扫 12 次，
慢机器也能等到。

指针在登录页出现，开机页上没有——那 0.42 秒是一张静止的画，光标停在上面像一粒
灰尘。开机页上的 dock 图标仍然只是装饰；能点的那个在 X 会话里，见下一节。

## X11：桌面变成了一个 X 客户端

`wm/lyra-wm.c` 是 Lyra 自己的窗口管理器。有意思的地方在于它没有引入任何新的绘图
代码：它链的是同一份 `fb.c`、`font.c`、`icons.c`，只是把 `g_fb.buf` 从 `/dev/fb0`
指到一块 `XImage` 上。圆角、渐变、4-bit 字库、图标位图全部照旧，X 只负责把这块
内存送到屏幕上，再把事件送回来。

它做的事很少，但都是窗口管理器该做的：

- 把每个顶层窗口 reparent 进一个 Lyra 画出来的框里，上面 30 px 是标题栏，
  活动窗口有一条 2 px 的强调色线；左边三盏灯是真的按钮：红灯关闭、黄灯最小化、
  绿灯最大化，失焦时三盏灯一起变灰
- 窗口本身是 X 的矩形，用 SHAPE 扩展在 frame 上裁出 14 px 圆角，外面再留 1 px
  描边——没有合成器时，这是让窗口看起来像卡片而不是截图框的唯一办法
- 新窗口如果和已有窗口完全重合，自动错开 42×34——两个 xterm 不该叠成一模一样
- 根窗口上画壁纸、时钟和 dock；点击 dock 的图标 fork 一个客户端出来
- `F2` 开一个新终端，`F3` 把最后一个最小化的窗口叫回来；dock 最右边那格也可以
  （键盘比 QEMU 的相对鼠标可靠，调试时用它们）
- `F1` 交出屏幕：窗口管理器退出，`init` 杀掉 X、切回 VT1、把 framebuffer 桌面
  重画出来。一个会话必须有出口

编译和别的目标分开，因为它是整棵树里唯一一个动态链接的二进制：

```bash
make wm        # build/minimal/lyra-wm
```

它必须链 `libX11`，因此也就链上了 glibc。这是有意的取舍：**只有需要说 X 协议的
那个进程付 libc 的账**，`init`、终端、安装器仍然是静态、无依赖的。

## 动起来

X 没有动画这个概念：窗口要么在这儿，要么不在。所以这里的每段动画都是两种东西
之一——对真实窗口做几何补间，或者以 60 Hz 重画 dock 那一条带子。没有合成器，
没有离屏合成，一帧就是一次 `memcpy` 加一次只覆盖变化区域的 `XPutImage`。

- **悬停放大**：光标离哪个图标近，哪个图标就长大，邻居按高斯衰减跟着长大一点，
  并且被推开。这不是线性插值——是一个每帧衰减速度的弹簧，所以手指停下来的瞬间
  图标会轻微过冲一点，再落回去
- **启动跳跃**：客户端从 fork 到 map 要几百毫秒，这段时间 dock 上什么都不动会让人
  以为没点上。图标在这段时间里上下跳三下，窗口一到就停
- **从图标里长出来**：新窗口的 frame 一开始就是图标那么大，260 ms 里长到它该在的
  位置。这段时间里只有框、没有内容——一个 65 px 的洞会把终端裁成几行碎片，而一个
  被改二十次大小的 xterm 会把整个动画时间花在重画字符网格上。内容是落地那一刻才
  上屏的
- **收进 dock**：黄灯不是隐藏，是缩成 dock 中心的一小块再消失；F3 或 dock 最右边
  那格反向演一遍
- **放大**：绿灯在 220 ms 内把 frame 推到 dock 上方的最大矩形，标题栏全程可见

时间是用毫秒算的，不是帧数。慢机器上会少画几帧，但窗口该到的时候还是会到——
这条是拿 QEMU 无 KVM 的 TCG 模式试出来的：按帧数算的补间在那里被拉长到了 900 ms。

> `shots/x11-wm.png` 是光标停在 dock 第二个图标上的样子；`shots/x11-open.gif`
> 是从点击到窗口长成的十二帧。

## X11 怎么进到盘里

`tools/fetch-x11.sh` 从清华/腾讯的 Ubuntu 24.04 池子里取 139 个 deb，解包之后
**只保留那些二进制真正够得着的文件**：Xorg 与它的模块、`xterm`、`xkbcomp`、`xeyes`、
`xkb` 键盘表、`X11/misc` 点阵字库，以及从这些 ELF 的 `NEEDED` 递归出来的共享库。
解压后 35 MB，压进 initramfs 之后约 17 MB。

清单是钉死的：**每个包都带 URL 和 sha256**。镜像池会往前滚——索引里写着
`libc6 2.39-0ubuntu8.9`，池子里已经是 `8.12`，按名字装就是九个 404。钉住的清单
一年后还能构建出同一棵树。

```bash
tools/fetch-x11.sh                 # -> vendor/x11/（不进 git）
LYRA_DEB_CACHE=/path/to/debs tools/fetch-x11.sh   # 用现成的 deb 缓存
```

`vendor/x11/` 的布局直接就是目标根目录：库放在 `/lib/x86_64-linux-gnu`（initramfs
里的 `/lib` 是真目录，装着内核模块，不能是 Ubuntu 那个指向 `/usr/lib` 的符号链接），
`/lib64/ld-linux-x86-64.so.2` 手动指过去。

登录之后 `init` 做的事：

1. 把 `/dev/tty0` 从 `KD_GRAPHICS` 放回 `KD_TEXT`——控制台不松手，X 的那次 VT
   切换就永远等不到
2. fork `Xorg :0 -keeptty`，**等 `/tmp/.X11-unix/X0` 出现**，而不是睡固定秒数
3. 从 `/tmp/X.log` 里读出 X 选了哪个 VT，自己切过去（X 不会替别人切）
4. fork `lyra-wm`，等它退出；它退出就等于会话结束
5. 切回 VT1、重新 `KD_GRAPHICS`、重画 framebuffer 桌面

X 起不来的时候（没有 `vendor/x11`、或者服务器自己退了）这一段直接跳过，
下面的 framebuffer 桌面照常工作——`minimal` 分支就是这么跑的。

## 组件：本体之外的一切

系统分两层：

| 层 | 内容 | 装不装 |
|---|---|---|
| 本体 | 内核、init、busybox、自研桌面、HTTPS 客户端、lyrapkg | 一定有 |
| 组件 | 编辑器、语言、数据库、编译器、SSH…… | 想要的才装 |

组件是普通的 `tar.gz`，解包到 `/` 就能用——没有依赖求解器，没有数据库，每个包
都能独立运行。仓库是一行一个组件的索引：

```
nano|8.2|282115|f63c5e37...|editors|nano text editor with syntax highlighting
```

启动页按 **P** 打开组件目录：↑↓ 选，Enter 装，R 卸，U 刷新；终端里也可以用
`lyrapkg list / install / remove`。目录页和命令行共用同一份索引、同一个下载器。

来源按顺序找三处：网卡起来之后的仓库（`/etc/lyrapkg.conf` 的 `LYRAPKG_URL`）、
光盘上的 `/media/repo`、装到硬盘时带过去的 `/repo`。所以一张盘不联网也能装；
袖珍安装只有目录、没有包，必须联网。

目前移植过来的：

| 组件 | 版本 | 大小 | 说明 |
|---|---|---|---|
| nano | 8.2 | 275 KB | 语法高亮、快捷键提示 |
| Lua | 5.4.7 | 174 KB | 解释器 |
| SQLite | 3.46.1 | 600 KB | 命令行 shell |
| TCC | 0.9.27 | 100 KB | 能在机器上直接编 C |
| dropbear | 2024.86 | 477 KB | SSH 服务端 + 客户端 |

全部 musl 静态链接，单文件，不依赖系统里有任何共享库。

## 三种安装方式

安装器第二步选，选完才进确认页：

| 方式 | 面向 | 装什么 | 预计占用 |
|---|---|---|---|
| 典型安装 | 台式机 | 本体 + 全部五个组件 | 约 10 MB |
| 便携安装 | 笔记本 | 本体 + nano / Lua / dropbear | 约 8 MB |
| 袖珍安装 | 什么都不装 | 只有本体，目录页仍在 | 约 6 MB |

组件不是"装进某个目录"了事：安装器把选中的包解成一个**第二个 initramfs**，
和系统本体一起写进 `/boot/components.cpio.gz`，GRUB 用两个文件启动：

```
initrd /boot/initramfs.cpio.gz /boot/components.cpio.gz
```

内核会把两个 cpio 依次解到根上，于是装好的系统一开机就带着选中的组件——不需要
udev、不需要 overlay、也不占额外的分区。袖珍安装同样写这个文件，里面只有
`repo/index`：页面在，东西不在，正好是"什么都不装"。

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
| init（静态，含字库、开机页和安装器） | 4.4 MB | 4.4 MB | 2.1 MB |
| HTTPS 客户端（mbedTLS，静态） | – | – | 1.6 MB |
| initramfs.cpio.gz（latest/stable 含 X11 层，解压 35 MB 压成 17 MB） | 21.3 MB | 21.3 MB | 2.8 MB |
| 组件仓库（5 个包 + 索引） | 1.7 MB | 1.7 MB | 1.7 MB |
| 安装器要写的 GRUB 组件 | 146 KB | 146 KB | 146 KB |
| **ISO** | **41.4 MB** | **40.5 MB** | **7.7 MB** |

X11 层让 latest 从 24 MB 长到 41 MB，这是"能跑别的软件"的价钱：一个 X 服务器、
一个终端、一套 glibc。`minimal` 不带它，所以还是 7.7 MB——它证明下面那层从来没
依赖过 X。

minimal 的 init 只有 2.1 MB，是因为字库用了精简档：去掉 24px 标题字库（1.6 MB），
正文从 GB2312 全集 7544 字收到一级 4536 字（0.8 MB），标题回落到 16px。
多出来的 1.6 MB 是 HTTPS：busybox 1.36 的 TLS 只到 TLS 1.2，而且它那条 ECDHE/X25519
路径跟现在的服务器握不上手（对端直接回 `alert 20: bad_record_mac`），所以 `https://`
交给 `src/https.c`——自己写 DNS、mbedTLS 做握手，1.6 MB，比静态 OpenSSL 的 6.2 MB 小。
另外 GRUB 只装菜单真正用到的模块——不带 `unicode.pf2`（2.4 MB）、不带 EFI 镜像。
最后加的 1.7 MB 是组件仓库：它本来可以只在网上，但带上之后一张盘就能离线装全部组件，
这笔买卖在"体验优先"的前提下很划算。

## 构建

仓库里三个 git 分支，切过去直接 `make iso` 就是对应版本：

```bash
git checkout latest    && make iso     # -> lyra-latest.iso
git checkout stable    && make iso     # -> lyra-stable.iso
git checkout minimal   && make iso     # -> lyra-minimal.iso
```

也可以不切分支，用变量指定：

```bash
make VARIANT=minimal iso
```

三个分支的 `src/` 完全一致，`git diff latest stable` 只有 `Makefile` 里
`VARIANT ?=` 那一行。ISO 里嵌着构建时间，所以自己构建出来的镜像和发布的
SHA256 不会相同——内容是一样的，只有时间戳不同。

首次构建需要准备内核（`vendor/` 不进 git）：

```bash
tools/fetch-x11.sh                     # 拉 X11 层（latest / stable 需要）
tools/fetch-kernels.sh                 # 下载 latest / stable 的 Arch 内核包
KSRC=/path/to/linux-6.18.63 tools/build-kernel.sh   # 编 minimal 内核
tools/build-components.sh              # 编 5 个组件，生成 repo/
sudo apt install libmbedtls-dev        # minimal 的 HTTPS 客户端
```

`build-components.sh` 是唯一会去网上下源码的脚本（nano / Lua / SQLite / TCC /
dropbear / ncurses / zlib），一次编完落到 `build/components-out/`，再打包成
`repo/pkgs/*.tar.gz` 和 `repo/index`。`repo/` 不进 git，`make iso` 时如果它不存在
就只是没有组件，系统本体照常启动。

`fetch-kernels.sh` 从清华镜像拉 `linux-7.3.4.arch1-1` 和 `linux-lts-6.18.63-2`
两个包，只取 `vmlinuz` 和 `e1000.ko.zst`。

## 运行

```bash
tools/run.sh            # 默认分支，有窗口
tools/run.sh minimal    # 指定分支
```

等价的手动启动：

```bash
qemu-system-x86_64 -cdrom lyra-minimal.iso -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0
```

启动后按 **I** 安装到硬盘，按其他键进入终端。`uname -a` 会告诉你真正的心是谁。

## 安装到硬盘

ISO 里带图形安装器，启动页按 **I** 进入。不依赖 grub-install、不依赖包管理器，
也不联网——所有东西都在盘上。

| 步骤 | 做什么 |
|---|---|
| 1 选择磁盘 | 扫 `/sys/block` 下的 `sd*`/`vd*`，显示容量，↑↓ 选择 |
| 2 安装方式 | 典型 / 便携 / 袖珍，↑↓ 切换，页面写明各自装什么 |
| 3 确认 | 列出安装方式、分区方案（MBR · 单分区 ext2 · 1 MiB 对齐）、引导方式、预计占用 |
| 4 安装 | 六步，各有状态点和进度条：写引导记录 → 建 ext2 → 拷内核 → 拷 initramfs → 装组件 → 写配置 |
| 5 完成 | Enter 重启，或 Esc 继续用光盘系统 |

写到盘上的东西：

| 位置 | 内容 |
|---|---|
| LBA 0 | GRUB `boot.img`（前 446 字节）+ 自己拼的 MBR 分区表 |
| LBA 1..284 | `core.img`，内嵌 `biosdisk/part_msdos/ext2/normal/linux/all_video`，prefix 固定 `(hd0,msdos1)/boot/grub` |
| LBA 2048.. | ext2 分区，装 `/boot/vmlinuz`、`/boot/initramfs.cpio.gz`、`/boot/components.cpio.gz`、`/boot/grub/grub.cfg` |

`core.img` 是构建时 `grub-mkimage` 生成的，模块全内嵌——装好的盘上没有
`/boot/grub/i386-pc` 目录，只有一个配置文件，所以运行时不能再加载模块。
`boot.img` 里只需要 `kernel_sector = 1`（默认值），core.img 连续写在 LBA 1 就能启动。

虚拟机里要给它一块盘：

```bash
qemu-system-x86_64 -cdrom lyra-latest.iso -m 512 -vga std \
  -drive file=disk.img,format=raw,if=ide
```

Arch 内核把 `ata_piix`（IDE 控制器）、`cdrom`、`sr_mod`、`isofs` 都做成了模块，
initramfs 里带了这四个 `.ko`，启动时按顺序 `finit_module`，否则既看不到硬盘也读不了光盘。
minimal 分支把它们全编进内核，不加载任何模块。

## 实测

```
latest  lyra:/# uname -a
        Linux lyra 7.3.4-arch1-1 #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:02:39 +0000 x86_64 GNU/Linux

stable  lyra:/# uname -a
        Linux lyra 6.18.63-2-lts #1 SMP PREEMPT_DYNAMIC Wed, 11 Nov 2026 19:03:11 +0000 x86_64 GNU/Linux

minimal lyra:/# uname -a
        Linux lyra 6.18.63 #1 Sun Nov 22 13:56:28 CST 2026 x86_64 GNU/Linux
```

三个分支的网络都实测过：`ping -c 2 10.0.2.2` 收到 2/2 回复，`nslookup example.com`
解析出 IPv4 与 IPv6 地址。minimal 用的是内建 e1000，不加载任何模块。

开机时序是量出来的，不是估的——`/proc/uptime` 每一行都打到串口：

```
init 拿到 framebuffer   1.13 s
logo 上屏               1.16 s
登录页可以输入           2.5 s
```

这里的时间都是内核计时；加上固件和 GRUB，QEMU 里从加电到能敲键盘约 4 秒。

minimal 的 HTTPS 是端到端验过的，不是"驱动 probe 成功"那种：

```
minimal lyra:/# wget -O /tmp/a https://example.com
                TLS TLSv1.2, TLS-ECDHE-ECDSA-WITH-CHACHA20-POLY1305-SHA256
                saved 928 bytes
minimal lyra:/# head -c 15 /tmp/a
                HTTP/1.1 200 OK
```

`https://` 走 `src/https.c`，`http://` 仍然走 busybox，由 `/etc/profile` 里的一个
函数分流——ash 里函数优先于 applet，所以 `wget` 这个名字不用改。

三个分支都跑完了完整安装，装好的盘拔掉光盘能自己起来（内核分别是 7.3.4-arch1-1、
6.18.63-2-lts、6.18.63）。

组件系统是三种安装方式各跑了一遍的：

```
典型   便携安装之外再加 sqlite 和 tcc，装完 lyrapkg list 五个都标 [installed]
便携   lyrapkg list -> nano [installed] lua [installed] dropbear [installed]
                    sqlite / tcc 未安装，nano --version 在硬盘系统上可用
袖珍   第一次打开目录五项全是"未安装"；选中 nano 回车，从 10.0.2.2:8000
       下载 275 KB、校验、解包，退出目录后 `nano --version` 直接能用
```

袖珍那次是唯一走网络的：它的第二个 initramfs 里只有 `repo/index`，没有包。
便携/典型则把包也带上了，断网也能装。

组件目录 `store.png`、装好之后的 `store-installed.png`、安装方式页 `install-mode.png`、
便携安装后的硬盘系统 `install-portable-boot.png`。

截图在 `shots/`：开机 logo `boot.png`、缩小左滑的中途 `boot-handoff.png`、
登录页 `login.png` 与输入密码后的 `login-typed.png`，
framebuffer 桌面（`minimal` 登录后就是它，`latest`/`stable` 按 `F1` 退出 X 后回到它）
`latest.png`、`stable.png`、`minimal.png`；X 桌面 `x11-desktop.png`，dock 上的
放大 `x11-wm.png`，窗口从图标长出来的十二帧 `x11-open.gif`，标志的 1× 与放大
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

第二个坑更安静：fbcon 会在你画完的东西上继续写字。内核任何一条 printk（包括
自己往 `/dev/kmsg` 打的调试信息）都可能变成屏幕角上一个孤零零的字符——第一版
开机页右下角就挂着一个来源不明的 `37`。init 拿到 framebuffer 后第一件事是把
控制台切到 `KD_GRAPHICS`，从此 fbcon 不再碰这块屏幕，日志只走 kmsg 和串口。

## 已知限制

**硬件**——这一节决定它能不能装在你的机器上：

- 磁盘只认 IDE/PIIX（`ata_piix`）：没有 AHCI、没有 NVMe，
  绝大多数 SATA 与 NVMe 机器在安装器里一块盘都看不到
- 输入只认 PS/2（`psmouse`）：没有 `usbhid` / `xhci_hcd`，USB 键鼠不动
- 网络只有 e1000（Intel 82540EM，QEMU 的型号）；`latest` / `stable` 把它编成模块，
  `minimal` 编进内核
- 网络是固定 IP（`10.0.2.15`，QEMU user net），没有 DHCP 客户端
- `minimal` 是单核、无 ACPI、无 USB、无模块：换硬件要重编内核

**系统**：

- 从光盘跑时 initramfs 全在内存里，重启即还原；装到硬盘后才有持久化
- 只支持 32bpp framebuffer
- 终端只处理 ASCII 和少量 ANSI 序列，中文不显示
- 组件列表写死在 `src/store.c`（只有中文说明和排序），仓库里多出来的组件不会
  自动出现在目录页；要让新组件上榜得改那一行，重编 init
- 组件按 x86_64 + musl 静态编译，换架构要重编；目前没有签名，只有 sha256
- `minimal` 的 HTTPS 不校验证书：没有 CA store，和 busybox 的取舍一样；也没有浏览器，
  `wget` 能拿到 https 页面，但"用浏览器上网"要求另一套东西
- 登录页不校验密码：没有用户系统，回车即进；`Esc` 清空输入
- X 只在 `latest` / `stable` 上：`minimal` 不带 X11 层，登录后直接是 framebuffer
  桌面和终端
- `xorg.conf` 把输入设备写死成 `/dev/input/event1`（键盘）和 `event2`（鼠标）：
  没有 udev，X 自己发现不了设备。换机器要改这两行
- X 在 VT2 上，`F1` 退出会话后切回 VT1；两个 VT 之间没有别的切换方式
  （`Ctrl+Alt+F2` 这类组合键没有配置）
- 合成器、窗口阴影、透明：都没有。SHAPE 只能让窗口不是矩形，不能让它半透明
- GRUB 菜单默认隐藏（`timeout_style=hidden`），开机时按住 Shift 才出现

## 许可

Lyra 自己的代码是 MIT，见 [`LICENSE`](LICENSE)。

ISO 里还打包了 Linux 内核（GPL-2.0）、BusyBox（GPL-2.0）、GRUB（GPL-3.0）、
mbedTLS（Apache-2.0），以及组件仓库里的 nano / Lua / SQLite / TCC / dropbear。
每个组件的版本、许可证与源码地址都列在 [`THIRD-PARTY.md`](THIRD-PARTY.md)；
分发 ISO 时保留这两个文件即可。

## 目录

```
lyra/
├── src/                init（PID 1）、安装器、组件目录、终端、fb、字体、图标
│   ├── boot.c          开机页、缩小左滑的转场、登录页
│   ├── keymap.c        US 键位表（终端与登录框共用）
│   ├── store.c         组件目录页（P 键）
│   └── lyrapkg          命令行组件安装器（装进 /bin）
├── wm/lyra-wm.c        窗口管理器：唯一动态链接的二进制，链 libX11
├── variants/           三个分支的变量：内核、字体档、是否带 X11、ISO 名
├── boot/
│   ├── grub/           grub.cfg 模板（@TITLE@ 由构建替换）
│   └── xorg.conf       给没有 udev 的机器写死的 X 配置
├── vendor/             预编译内核与模块（fetch-kernels.sh 获取）
│   ├── latest/         vmlinuz + e1000.ko（7.3.4）
│   ├── stable/         vmlinuz + e1000.ko（6.18.63-lts）
│   └── minimal/        bzImage（自建）
├── repo/               组件仓库：index + pkgs/*.tar.gz（build-components.sh 生成）
├── tools/              build.sh / build-kernel.sh / build-components.sh
│                       fetch-kernels.sh / fetch-x11.sh / run.sh / shot.sh
│                       x11-pkgs.txt 是钉死 URL 与 sha256 的 deb 清单
│                       build.sh 还会用 grub-mkimage 生成安装器要写的 core.img
├── shots/              实测截图
├── LICENSE             MIT（Lyra 自己的代码）
├── THIRD-PARTY.md      内核、BusyBox、GRUB、组件包的许可证与源码地址
└── lyra-*.iso        三个分支的可启动镜像
```
