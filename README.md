# Lyra

> **1.4.8** · 2026-12-17
>
> 桌面不再是壁纸：主目录、桌面、文件系统、光盘和 `~/Desktop` 里的东西都以图标
> 出现；右下角有一双跟着指针转的眼睛，可以拖、可以关、右键桌面就是小组件列表。
> 1.4.6 让 `lyrapkg` 能读外部仓库：Deb 的索引、依赖解析、下载解包全通；
> RPM 支持直接 URL 解包，仓库级依赖解析暂不做（索引 78 MB）。
> 1.4.7 给 Deb 加了 glibc 门槛：套件按目标根的 glibc 选，`libc6` 永不安装，
> 计划里任何一条版本不够就一个文件都不解。
> 1.4.8 把内核模块扩到约两百个（存储、文件系统、有线网卡、输入、虚拟机），
> 启动时按设备的 modalias 交给 busybox modprobe，只有真硬件才加载。
> 装到硬盘的系统，根在 ext2 上；Live 无密码；组件目录在 Live 里只是任务清单。
> 没有 udev、没有无线、没有合成器，具体边界见 [已知限制](#已知限制)。

同一个系统，三个分支。脸是自己的——启动画面、4-bit 抗锯齿字库、终端手感，都是自绘的；
心是 Linux 的——内核、驱动、网络栈、文件系统全部现成，一行内核代码都不用自己写。

| 分支 | 内核 | ISO | 定位 |
|---|---|---|---|
| `latest` | Linux **7.3.7**-arch1-1 · Arch 预编译 | 86 MB | 上游最新 + X11 桌面 |
| `stable` | Linux **6.18.67**-1-lts · Arch 预编译 | 84 MB | LTS 长期支持 + X11 桌面 |
| `minimal` | Linux **6.18.63** · 自建 tinyconfig，SMP | **19 MB** | 没有 X，纯自绘桌面 |

三个分支共用同一份 `src/`，差异全部收在 `variants/*.mk` 的几行变量里：
用哪个内核、带不带模块和 X11 层、编完整字库还是精简字库。

## 下载

三个分支的 ISO 和 `SHA256SUMS` 在 [Releases](https://github.com/xiaowu152/lyra/releases/latest)。
下完先验一遍：

```sh
sha256sum -c SHA256SUMS
```

## 现在的优先级：体验

从 2026-11-15 起，Lyra 不再追体积纪录。`record` 分支留在归档里，主线只做一件事：
**让它好用**。镜像小、开机快是设计收敛的结果，不是 KPI——为了一个好用的系统，
该装的东西就装，该花的内存就花。

`minimal` 因此从"最小可运行"变成"自带桌面的系统本体"：启动页、终端、安装器、
HTTPS 客户端，加上下面这套组件机制。19 MB 的 ISO 里系统本体只占 8 MB，
剩下 1.7 MB 是可选组件的仓库。

## 开机这几秒

按下电源之后，先看到的是一个安静的菜单：mark、`Lyra 1.3`、一个条目，
两秒后自己进系统。再往后屏幕上不该出现任何一行字：

| 阶段 | 时间 | 屏幕上 |
|---|---|---|
| GRUB 菜单 | 2 s | 深色底、居中的 mark，倒计时结束自动启动 |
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

GRUB 也换上了同一套视觉：深色渐变、居中的 mark、一行 `Lyra 1.3 (latest)`，
和开机 logo 是同一个图形。主题在 `boot/grub/themes/lyra`，由
`tools/gen-grub-theme.py` 生成位图，字体在构建时用 `grub-mkfont` 现切，
所以每个分支显示的内核版本都是自己的。装到硬盘时安装器会把目录一起复制过去，
光盘和硬盘的菜单长得一样。

登录页首次启动要求设置密码，之后每次开机都要校验。`/etc/lyra/shadow` 里存的
是 `sha256("lyra:" + 密码)` 的十六进制，比较走常数时间；没有 PAM，也不需要——
这一层只回答"是不是同一个人"。

从加电到能敲键盘，QEMU 里大约 5 秒：固件一秒，GRUB 菜单两秒，内核一秒，剩下的
就是这段动画。

录屏在 `shots/boot.mp4`：1024×768、60 fps、4.35 秒、没有声音。它比看起来难拍——
QEMU 每 `screendump` 一帧都会让 vCPU 停一下，可客户机的时钟不会停，于是 0.56 秒
的转场在画面里只剩 0.2 秒，而且越到后面跳得越厉害。最后的拍法是：让 ISO 用 8 倍
慢速跑一遍转场，再按画面本身（标志的面积和质心，都是单调的）把这些帧均匀放回
0.56 秒的时间轴；打密码、变黑、进桌面这几段同样按画面内容对齐，因为录屏的时间戳
本身也会漂。
片子里每一帧都是系统真实画出来的，只是采样比实机更密。

## 鼠标

`minimal` 没有 X，也没有合成器：指针是 13×21 的位图，直接写进 scanout。它从不进入背缓冲，
所以移动指针的代价是两次小矩形拷贝——一次把旧位置擦回背景，一次画新位置——而不
是重绘整页。

PS/2 这条路在两个地方不一样。自建的 minimal 内核把 i8042 和 psmouse 都编进去了，
开箱即有。Arch 的内核只把 i8042 编进去，psmouse 是模块：ISO 把整套模块放在
`/lib/modules/<release>/`，`init` 读到 serio 设备的 modalias 后交给 busybox
`modprobe` 加载；少了这一步，端口在、设备不在，看起来就像“系统不支持鼠标”。

配这个模块时踩到一个坑：`finit_module()` 返回 0 不代表设备已经出现。驱动注册成
功，probe 还要几百毫秒，`/dev/input/event*` 才会多出一个节点。第一版只 `usleep`
了 120 ms，结果每次开机都判成"没有鼠标"。现在改成每 80 ms 扫一次，最多扫 12 次，
慢机器也能等到。

指针在登录页出现，开机页上没有——那 0.42 秒是一张静止的画，光标停在上面像一粒
灰尘。开机页上的 dock 图标仍然只是装饰；能点的那个在 X 会话里，见下一节。

## X11：X 负责窗口，Lyra 负责像素

`wm/lyra-wm.c` 是 Lyra 自己的窗口管理器。它没有引入任何新的绘图代码：链的是
同一份 `fb.c`、`font.c`、`icons.c`，只是把 `g_fb.buf` 从 `/dev/fb0` 指到一块
`XImage` 上。圆角、渐变、4-bit 字库、图标位图全部照旧，X 负责把这块内存送到
屏幕上，再把事件送回来。

### 别再叫它“X11 应用”

这套桌面里真正用 X 绘图的只有两个：**Xorg** 和 **xterm**。自研的五个 GUI 是
另一种东西——**像素 surface 客户端**：

| 程序 | 窗口里的像素谁画 | X 做什么 |
|---|---|---|
| Xorg | X 协议与显卡驱动 | 全部 |
| xterm | X 核心字体、X 绘图原语 | 全部 |
| lyra-wm | `fb.c` / `font.c` / `icons.c` | 给窗口、送事件、焦点、SHAPE 圆角、`XPutImage` 上屏 |
| lyra-fm | 同上 | 同上 |
| lyra-store / lyra-install | 同上（`src/xui.c` 包一层窗口） | 同上 |
| lyra-term（fb 分支） | 同上 | 无 X，直接写 framebuffer |

也就是说：**X 只给一个框、一张画布和一套事件；内容一个像素都不归 X 管。**
把它们叫“X11 应用”是名不副实，准确的说法是“跑在 X 上的 Lyra surface”。

为什么这么选：4-bit 抗锯齿字库、中文、圆角、统一的视觉，X 核心字体都没有；
走 Xft 会把 freetype/fontconfig 变成所有客户端的硬依赖，而且字形渲染会和登录页、
安装器、framebuffer 桌面分叉。代价也要认：没有 X 的字体缓存、没有硬件合成、
每帧一次 `XPutImage`，窗口是“贴上去的图”，不是 X 原生绘制的界面。

既然窗口还是 X 窗口，客户端礼仪就得到位。`src/xclient.c` 的
`xclient_announce()` 统一设置 `WM_CLASS`、`_NET_WM_NAME`（UTF-8，中文标题在
别的窗口管理器里也不会乱码）、`_NET_WM_PID`、最小尺寸和 `WM_DELETE_WINDOW`。
`xprop` 能查到：

```
WM_CLASS(STRING) = "lyra-fm", "LyraFm"
_NET_WM_NAME(UTF8_STRING) = "文件管理器"
_NET_WM_PID(CARDINAL) = 21168
WM_NORMAL_HINTS: minimum size 560 by 360
WM_PROTOCOLS: WM_DELETE_WINDOW
```

它做的事很少，但都是窗口管理器该做的：

- 把每个顶层窗口 reparent 进一个 Lyra 画出来的框里，上面 30 px 是标题栏，
  活动窗口有一条 2 px 的强调色线；左边三盏灯是真的按钮：红灯关闭、黄灯最小化、
  绿灯最大化，失焦时三盏灯一起变灰
- 窗口本身是 X 的矩形，用 SHAPE 扩展在 frame 上裁出 14 px 圆角，外面再留 1 px
  描边——没有合成器时，这是让窗口看起来像卡片而不是截图框的唯一办法
- 新窗口如果和已有窗口完全重合，自动错开 42×34——两个 xterm 不该叠成一模一样
- 根窗口上画壁纸、时钟、桌面图标和 dock；桌面图标双击打开文件管理器，
  右下角那双眼睛画在壁纸上，跟着指针看，不占窗口、不抢焦点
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

## 桌面

桌面是一块真的地方，不是壁纸：

- 固定图标：`主目录`（/root）、`桌面`（/root/Desktop）、`文件系统`（/）、
  插着盘时的 `光盘`（/media）
- 然后是 `/root/Desktop` 里的东西。构建时放了一份 `欢迎.txt`，所以第一次开机
  桌面不会是空的
- 单击选中，双击打开：文件夹和文件都交给 `lyra-fm`，文件会打开它所在的目录
- 图标按 5 列排，超过一屏就换行；窗口永远盖在图标上面，因为图标画在壁纸里
### 桌面小组件

右下角两个眼睛是第一个小组件：白眼球、深色瞳孔，跟着指针转。它不是 xeyes
进程，是 WM 在壁纸上画的——xeyes 的窗口背景是写死的黑，放在深色桌面上像一块
补丁；而且窗口会抢焦点、会被盖住。

**可以拖，也可以关。** 按住眼睛拖到任意位置（不会滑到 dock 底下或屏幕外）；
右键桌面空白处，或没有窗口时按 `W`，打开“桌面小组件”面板：

```
桌面小组件
拖动可移动 · 这里能开关 · 以后还会有更多
  眼睛                          [开启]
↑↓ 选择 · Enter 开关 · 右键桌面可再打开 · Esc 关闭
```

面板里 ↑↓ 选、Enter 或空格开关、Esc 关闭；鼠标点行也能开关。位置和开关状态
写在 `/root/.config/lyra/widgets.conf`，一行一个组件：

```
eyes 1 804 534
```

装到硬盘的系统重启后照旧；Live 会话里 `/` 是内存，重启就回到默认位置。
加一个小组件就是往 `widgets[]` 里加一行，再在 `widget_draw()` 里加一个分支——
面板、拖动、持久化都是现成的。

## 程序屋（launchpad）

`A` 键，或者 dock 最左边那格四个小方块，打开程序屋。它列的不是"仓库里有什么"，
是**这台机器上能打开的东西**：`/usr/share/app/*.entry`，一行名字、一行路径、
一行 `type=gui|tui|cli`。

- `gui`：有自己窗口的程序（文件管理器、xterm），直接 fork/exec
- `tui`：在终端里画界面的程序（nano、sqlite3），forkpty 跑在 Lyra 自己的终端里
- `cli`：打开只等一行输入的解释器（lua、tcc），不进程序屋，终端里敲

判断标准是"有没有自己的界面"，不是"是不是字符画的"。装完 nano，程序屋里就有它；
点一下就能写东西，不用先开终端。

## 文件管理器（仅 latest / stable）

`lyra-fm` 和窗口管理器一样是 X 客户端，也一样把 `g_fb.buf` 指到 `XImage` 上，
用同一套 `fb.c` / `font.c` / `icons.c` 画。X 只负责把这块内存送到屏幕上，所以
它和开机页、桌面是同一种质感，而不是"另一个 GTK 程序"。

左边是“位置”栏：主目录、桌面、文件系统、组件仓库（`/repo`；Live 上是盘上的
`/media/repo`）、光盘（`/media`，只在这张盘真的在驱动器里时出现）。鼠标点一下
就跳过去，`Tab` 把焦点移到侧栏、↑↓ 选、Enter 进入。

右边是文件列表：↑↓ 选，Enter 进目录或预览，Backspace 上一级，N 新建、
D 删除（按两次）、R 重命名、C 复制，Q 退出。目录排在前，右边是大小和修改时间；
预览认得出二进制。dock 第三个图标打开的就是它，`/usr/bin/lyra-fm` 也可以在
xterm 里直接起；`lyra-fm /root/Desktop` 会直接从那个目录开始，文件参数则打开
它所在的目录并选中它。

窗口的圆角、标题栏、三盏灯不是它画的——那是 wm 的事；它只画窗口里面，尺寸由
`ConfigureNotify` 给。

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

0. **问设备，不问配置文件**：扫 `/dev/input/event*`，用 `EVIOCGBIT` 看每个节点
   的 capability——有 `KEY_A`..`KEY_Z` 的是键盘，有 `REL_X`/`REL_Y` 的是鼠标，
   有 `ABS_X`/`ABS_Y` 的是触摸板或数位板——然后写一份 `/tmp/xorg.conf`。1.0
   之前这里写死 `event1`/`event2`，在 QEMU 里对，在任何一台笔记本上都是错的
1. 把 `/dev/tty0` 从 `KD_GRAPHICS` 放回 `KD_TEXT`——控制台不松手，X 的那次 VT
   切换就永远等不到
2. fork `Xorg :0 -keeptty`，**等 `/tmp/.X11-unix/X0` 出现**，而不是睡固定秒数
3. 从 `/tmp/X.log` 里读出 X 选了哪个 VT，自己切过去（X 不会替别人切）
4. fork `lyra-wm`，等它退出；它退出就等于会话结束
5. 切回 VT1、重新 `KD_GRAPHICS`、重画 framebuffer 桌面

X 起不来的时候（没有 `vendor/x11`、或者服务器自己退了）这一段直接跳过，
下面的 framebuffer 桌面照常工作——`minimal` 分支就是这么跑的。

会话是有出口的：`F1` 退出、`F4` 进安装器。退出之后按 `X` 可以重新开一个，
不需要重启——一个回不去的全屏程序不是桌面，是陷阱。

## 登录

**Live 光盘没有登录页。** 光盘上没有一个“这台机器”可以保护，设的密码也活不过
断电，所以启动画面停一拍就直接进桌面，只写一行 `Live 会话 · 无需密码`。

**装到硬盘时才设密码。** 安装流程里有一页“设置登录密码”（至少 4 位，输两次），
写进目标盘的 `/etc/lyra/shadow`，一行 `lyra:<sha256>`，盐是用户名——不是完整的
账户系统，只是把「开机」和「用系统」分开的那道门。装完第一次开机输的就是它；
之后每次开机都要输对。连续错三次等 3 秒再试。

因为根在磁盘上，密码也就真的在磁盘上：关机、重启、换一块盘启动，都是同一个密码，
不会每次重新问你“第一次密码”。

## 网络

开机时 `init` 先扫 `/sys/bus/*/devices/*/modalias`，让 busybox `modprobe` 按
`modules.alias` 选网卡驱动（Intel/Realtek/Broadcom/Atheros 的几十种有线网卡，
以及 virtio-net、vmxnet3、hv_netvsc），找第一个不是 `lo` 的接口，然后交给
busybox 的 `udhcpc`——
不是自己写 DHCP 协议，而是自己写那个十行的 lease 脚本：`bound` 时配地址、
配默认路由、把 `$dns` 写进 `/etc/resolv.conf`。

QEMU 的用户态网络 5.9 秒拿到 `10.0.2.15/24`，网关 `10.0.2.2`，DNS `10.0.2.3`。
没有 DHCP 服务器时回退到旧的固定地址，系统信息卡片上会写「静态（DHCP 无应答）」，
而不是假装网络正常。

## 中文

终端是等宽字符网格，ASCII 一格 8 px，汉字要占两格 16 px。所以中文不是
"再画一层文字"：`term.c` 收 UTF-8 字节流、解成码点，宽字符占两个单元（第二格
放 `TERM_CONT`），绘制时 ASCII 走 13 px 的 mono 字库，汉字走单独生成的
16×17 点阵（GB2312 一级 3755 字 + 符号，4441 个字形，0.6 MB）。

行尾裁剪、滚动、退格都要知道"这一格是汉字的第二半"。这些是终端本来的工作，
只是以前用 `c < 128 ? c : '?'` 跳过了。

## 组件：本体之外的一切

系统分两层：

| 层 | 内容 | 装不装 |
|---|---|---|
| 本体 | 内核、init、busybox、自研桌面、HTTPS 客户端、lyrapkg | 一定有 |
| 组件 | 编辑器、语言、数据库、编译器、SSH…… | 想要的才装 |

组件的官方格式是 **`.lpkg`**：一个 tar.gz 容器，根是 `/`，里面多一份
`usr/share/lyrapkg/<name>.manifest`：

```
name=nano
version=8.2
arch=x86_64
entry=/bin/nano
type=tui
```

`entry` 和 `type` 决定它出现在程序屋的哪一格；安装器写盘时也读这份 manifest，
不再按名字写死一张表。1.4.4 及更早的 `.tar.gz` 包仍然能装，新仓库只发 `.lpkg`。

没有依赖求解器，没有数据库，每个包都能独立运行。仓库是一行一个组件的索引：

```
nano|8.2|282313|3ac31e59...|editors|nano text editor with syntax highlighting
```

启动页按 **P** 打开组件目录，X 桌面里点 dock 第二个图标（或从程序屋打开
“组件目录”）得到的是同一个页面的窗口版。**它有两种性格，取决于根在哪：**

| 根 | Enter | 状态列 | 什么时候写盘 |
|---|---|---|---|
| Live 光盘 | 加入 / 取消安装任务 | 待安装 / 未选 | 装系统时，由安装器写进硬盘 |
| 已安装的硬盘 | 立即安装 | 已安装 / 未安装 | 立刻 |

Live 里按 Enter **不会**调用 `lyrapkg`，只往 `/var/lib/lyrapkg/want` 写一行名字；
页面顶部写着 `Live 会话 · 这里只做选择，不会写进内存`。安装器的“安装方式”页会
显示“组件目录里另有 N 个安装任务”，确认页多一行“组件任务 · 目录另选 N 个”；
写盘时把 `want` 里的包解到目标盘，和模式自带的组件取并集。

已安装系统里没有“以后”这个时刻，所以 Enter 仍然是立即 `lyrapkg install`，
R 卸载；终端里也一直可以用 `lyrapkg list / install / remove`。

来源按顺序找三处：网卡起来之后的仓库（`/etc/lyrapkg.conf` 的 `LYRAPKG_URL`）、
光盘上的 `/media/repo`、装到硬盘时带过去的 `/repo`。所以一张盘不联网也能装；
袖珍安装只有目录、没有包，必须联网。

### 外部的 Deb / RPM 仓库

`lyrapkg` 也能读主流的二进制仓库。它不认识 dpkg/rpm 的数据库，只做三件事：
读索引、按名字解依赖、把包解到根。

```sh
lyrapkg deb update                 # 拉 Packages.gz，套件按本机 glibc 选
lyrapkg deb search editor
lyrapkg deb info hello
lyrapkg deb deps hello             # 递归依赖；缺依赖或 glibc 不够都退出 1
lyrapkg deb install hello
lyrapkg deb install --force hello  # 允许覆盖已存在的文件
lyrapkg deb remove hello
```

依赖按 `Depends` 的名字递归解析。强制检查的只有一条：`libc6 (>= X)`。目标根的
glibc 不够，整份计划在下载第一个包之前就被拒绝；`libc6`、`libc-bin` 是地基，
不安装，也不能 `deb remove`。其它版本约束（`libssl3 (>= 3.0.0)` 之类）仍然只
回答“在不在”。

套件不是写死的：≥2.41 用 trixie，≥2.36 用 bookworm，≥2.31 用 bullseye。也可以
自己钉住，但 glibc 门槛照过：

```
LYRAPKG_DEB_URL=https://mirrors.tuna.tsinghua.edu.cn/debian
LYRAPKG_DEB_SUITE=bookworm
LYRAPKG_DEB_COMP=main
LYRAPKG_DEB_ARCH=amd64
```

RPM 走另一条路：

```sh
lyrapkg rpm install https://.../which-2.21-20.el8.x86_64.rpm
```

`rpm2cpio | cpio` 解包，验证可用；但**没有实现 RPM 仓库索引**——AlmaLinux 8 的
`primary.xml.gz` 有 78 MB，解压后半 GB，在 6 MB 的系统里解析它不是“支持”，
是自欺。RPM 仓库级的依赖解析留到以后有增量索引再说。

三条边界要记住：

1. **不跑 maintainer 脚本**。deb 的 `postinst`、rpm 的 `%post` 都不会执行，
   所以依赖这些脚本的服务（systemd 单元、ldconfig、用户创建）不会生效。
2. **压缩格式有限**。Debian bookworm 的 `data.tar.xz` 能解；Ubuntu 24.04 的
   `data.tar.zst` 会明确报错，因为这个 busybox 没有 zstd。
3. **`--root` 遇到 usrmerge 会绕**。Debian 的 `/lib` 是指向 `usr/lib` 的链接，
   解到临时根时符号链接的解析和真实根不同；装到 `/` 没有这个问题。

只解析 `Depends`，还没读 `Pre-Depends`。

最重要的现实：Lyra 不是 Debian。系统里的 glibc 是随 Xorg 带进来的那一份（2.39），
Deb 的包只能按它挑；`libc6` 自己永远不进这个根。`hello` 这种只要求 2.14 的包解完
就能跑；要求比目标根更新的 glibc 的包会被直接拒绝——装了也只会得到
`version 'GLIBC_2.36' not found`。这个工具解决的是“取合适的包并解包”，不是
“把 Debian 装进 Lyra”。

公开仓库是 `repo/` 的一份静态副本，放在 GitHub Pages：

```
https://xiaowu152.github.io/lyra/repo/
```

`lyrapkg update` 从这里拉索引，`install` 从这里下 `.lpkg`；换镜像只改
`/etc/lyrapkg.conf` 一行。`lyrapkg` 的输出是英文——xterm 没有中文字形，
中文在终端里只会显示成乱码。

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
| 典型安装 | 台式机 | 系统 + 全部五个组件 | 约 245 MB |
| 便携安装 | 笔记本 | 系统 + nano / Lua / dropbear | 约 240 MB |
| 袖珍安装 | 什么都不装 | 只有系统本体，目录页仍在 | 约 235 MB |

组件不再打成一个 initramfs。安装器把选中的包直接解到目标盘的根上，和在运行中的
系统里 `lyrapkg install` 的结果一模一样；同时把 `/media/repo` 复制到 `/repo`，
装完不联网也能继续装。袖珍安装只复制仓库、不装包：页面在，东西不在，正好是
"什么都不装"。

Live 会话里自己装过的组件也会一起带过去——模式自带的加上你点过的，取并集。

## 三个分支分别怎么来的

**latest** — 从 Arch 官方仓库拿 `linux` 包，`vmlinuz` 和 194 个模块原样塞进 ISO。
不 patch、不重编，`uname -a` 里就是 Arch 自己的编译时间。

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

关掉的：模块、cgroups、命名空间、审计、SELinux、声音、swap、
btrfs/xfs、绝大多数网卡驱动和文件系统。XZ 压缩，`CC_OPTIMIZE_FOR_SIZE`。

结果：**3.0 MB**，比发行版内核小 6 倍，`-j32` 两分半编完。安装器要读写硬盘，
所以这一版比原先多了块设备栈（SCSI/ATA/ext2/iso9660），代价约 0.4 MB。

## 体积构成

| | latest | stable | minimal |
|---|---|---|---|
| 内核（签过名） | 17.5 MB | 16.5 MB | 3.0 MB |
| init（静态，含字库、开机页、安装器与组件目录） | 5.0 MB | 5.0 MB | 2.7 MB |
| 内核模块（194 / 196 个，解压后） | 115 MB | 109 MB | – |
| HTTPS 客户端（mbedTLS，静态） | – | – | 1.8 MB |
| initramfs.cpio.gz（含 X11 层、客户端和模块，解压约 185 MB / 178 MB） | 57.8 MB | 56.5 MB | 5.4 MB |
| 组件仓库（5 个包 + 索引） | 1.7 MB | 1.7 MB | 1.7 MB |
| 安装器要写的 GRUB 组件 | 177 KB | 177 KB | 177 KB |
| GRUB 主题（位图 + 三号字体） | 0.4 MB | 0.4 MB | 0.4 MB |
| UEFI 链（ESP：shim + GRUB + MokManager + 证书） | 4.5 MB | 4.5 MB | 4.5 MB |
| **ISO** | **86 MB** | **84 MB** | **19 MB** |

X11 层加上四个 X 客户端（wm、文件管理器、组件目录、安装器）让解压根从 24 MB 长到
约 63 MB，这是"能跑别的软件、还能把它们放进窗口"的价钱。1.4.8 又加了 115 MB 的
内核模块（压缩进 initramfs 约 26 MB）——NVMe、几十种有线网卡、文件系统、输入设备、
虚拟机和显卡驱动，换的是"装到真机上有磁盘、有网、有键鼠"。
`minimal` 不带 X 也不带模块，19 MB——其中 4.5 MB 是 UEFI 那条链，系统本体仍然只有
8 MB。

1.0 的 init 从 4.4 MB 涨到 5.0 MB：终端里多了一套 16×17 的中文字库（4441 字，
0.6 MB），登录页多了 sha256，init 自己能写 X 配置、跑 DHCP。

minimal 的 init 只有 2.7 MB，是因为字库用了精简档：去掉 24px 标题字库（1.6 MB），
正文从 GB2312 全集 7544 字收到一级 4536 字（0.8 MB），标题回落到 16px。
多出来的 1.6 MB 是 HTTPS：busybox 1.36 的 TLS 只到 TLS 1.2，而且它那条 ECDHE/X25519
路径跟现在的服务器握不上手（对端直接回 `alert 20: bad_record_mac`），所以 `https://`
交给 `src/https.c`——自己写 DNS、mbedTLS 做握手，1.6 MB，比静态 OpenSSL 的 6.2 MB 小。
另外 GRUB 只装菜单真正用到的模块——不带 `unicode.pf2`（2.4 MB）、不带 EFI 镜像；
自己的三号字体是构建时切的，加起来不到 15 KB。主题位图约 340 KB，桌面和安装器
都从同一份 `boot/grub/themes/lyra` 取。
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
tools/fetch-efi.sh                     # 微软签名的 shim + Canonical GRUB
tools/gen-keys.sh                      # Lyra 的 Secure Boot 密钥（一次）
sudo apt install libmbedtls-dev        # minimal 的 HTTPS 客户端
```

`build-components.sh` 是唯一会去网上下源码的脚本（nano / Lua / SQLite / TCC /
dropbear / ncurses / zlib），一次编完落到 `build/components-out/`，再打包成
`repo/pkgs/*.tar.gz` 和 `repo/index`。`repo/` 不进 git，`make iso` 时如果它不存在
就只是没有组件，系统本体照常启动。

`fetch-efi.sh` 从 Ubuntu 的包里取三样东西：`shimx64.efi`（微软签）、
`grubx64.efi`（Canonical 签）、`mmx64.efi`（MokManager）。它们落到
`vendor/efi/`，不进 git。`gen-keys.sh` 生成 `keys/lyra.key` 与 `keys/lyra.cer`，
私钥同样不进 git；换一台机器构建要重新生成一对，或者把旧的一对带过去——
证书换了，机器上的注册也要重做。

`fetch-kernels.sh` 从清华镜像拉 `linux-7.3.7.arch1-1` 和 `linux-lts-6.18.67-1`
两个 150 MB 的包，只取 `vmlinuz` 和约 195 个模块。要带哪些名字写在 `extract-modules.py` 的清单里，依赖不必手写：`modules.dep`
在 Arch 的包里根本不存在（`depmod` 在安装后才跑），所以 `tools/extract-modules.py`
从每个 `.ko` 的 `.modinfo` 里读 `depends=`，自己算依赖闭包——这也是为什么
`nvme-core` 会带上 `nvme-auth` 和 `nvme-keyring`，而 `r8169` 会带上 `libphy`。
模块落到 `vendor/<branch>/` 后，`build.sh` 把它们放进 `/lib/modules/<release>/`，
再调 busybox `depmod` 生成 `modules.dep` 与 `modules.alias`；`init` 在启动时读每个
设备的 modalias 交给 `/sbin/modprobe`，不需要在 C 里写模块名。

## UEFI 与安全启动

同一张盘既能 BIOS 启动，也能 UEFI 启动。BIOS 走 El Torito
（`boot/grub/eltorito.img`，107 KB，图形模块全内嵌）；UEFI 走 ESP 里的三段链：

| 环节 | 谁签的 | 说明 |
|---|---|---|
| 固件 → shim | Microsoft UEFI CA | 只有微软签的 shim 能在出厂 Secure Boot 开着的机器上跑 |
| shim → GRUB | Canonical | shim 内嵌的 vendor 证书只认 Canonical 的 `grubx64.efi` |
| GRUB → 内核 | Lyra（`keys/lyra.key`） | `sbsign` 签的，证书要注册一次 |

前两环没有选择。自己编的 shim 要先注册进固件 db 才能启动，那和直接注册我们的
证书没有区别；微软也不会给一个小项目签 shim。Ubuntu 的 shim（15.8，微软签）
是唯一"出厂 Secure Boot 直接能跑"的入口，而它只接受 Canonical 签的 GRUB（2.12）。

第三环是我们的：内核用 `keys/lyra.key` 签名，公钥是 `keys/lyra.cer`（ISO 根目录
和 ESP 里各一份）。证书要进固件才作数，所以安装完写盘时，安装器会顺手把
`lyra.cer` 排成一条 `MokNew` 请求，并关掉 MokManager 的倒计时。重启后第一屏就是
蓝色菜单：

```
Perform MOK management
  Continue boot
  Enroll MOK          <- 选这个
  Enroll key from disk
  Enroll hash from disk
```

选 `Enroll MOK` → 确认 → `Reboot`，之后就再也不问。不用去 ESP 里翻文件。
这一步按一次是设计的：固件信任谁，应该由坐在机器前的人点头。

没走安装器、或者手动改过引导的机器，还是会在内核那一步停住：

```
error: bad shim signature.
error: you need to load the kernel first.
```

这是预期的——shim 过了，GRUB 也过了，只是它还不认识我们的证书。把 `lyra.cer`
注册进去就不再有这行：

- 固件设置里找 "Enroll key / db"，选 ISO 根目录的 `lyra.cer`（有的固件只认
  U 盘根目录的 `.cer`，拷过去即可）
- 已有 Linux：`sudo mokutil --import lyra.cer`，重启后按提示确认
- 批量部署：`sbctl enroll-keys` 之后把 `lyra.cer` 加进 db

注册是一次性的。之后固件信任这张证书，`shim → GRUB → 内核` 全程无提示。

QEMU 里试：

```bash
# UEFI，Secure Boot 关（最快）
qemu-system-x86_64 -cdrom lyra-1.3-latest.iso -m 512 \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=/tmp/OVMF_VARS.fd \
  -device VGA,edid=on,xres=1024,yres=768

# Secure Boot 开：OVMF 的 ms 变量里预置了微软密钥
cp /usr/share/OVMF/OVMF_VARS_4M.ms.fd /tmp/vars.fd
qemu-system-x86_64 -cdrom lyra-1.3-latest.iso -m 512 -machine q35,smm=on \
  -global driver=cfi.pflash01,property=secure,value=on \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.secboot.fd \
  -drive if=pflash,format=raw,file=/tmp/vars.fd \
  -device VGA,edid=on,xres=1024,yres=768
```

`xres/yres` 不是装饰：OVMF 默认给 1280×800，QEMU 的 stdvga 在这个模式下会把
32bpp 的 pitch 读错，画面变成横条。EDID 指定 1024×768 就正常，`-vga virtio`
也正常。真机的 GOP 不受这个模拟问题影响。

**装到硬盘也走 UEFI**：安装器读 `/sys/firmware/efi`。UEFI 启动时写保护性 MBR +
GPT（主表和备份表，CRC 都算），建 64 MB 的 ESP 并把上面那条链放进去，内核和
initramfs 放在后面的 ext2 分区；BIOS 启动时仍然写 MBR 和单分区 ext2。

FAT32 是安装器自己写的——initramfs 里没有 `mkfs.vfat`，minimal 的内核也没编
vfat。ESP 上只有 8.3 名字，目录写入不到一百行。`grub.cfg` 用
`search --file --set=root /boot/vmlinuz` 找根，不写 `(hd0,2)`：安装时是 hd0 的
盘，重启后可能变成 hd1。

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

ISO 里带图形安装器：X 桌面里按 **F4**，或者在 framebuffer 桌面按 **I**。不依赖
grub-install、不依赖包管理器，也不联网——所有东西都在盘上。

| 步骤 | 做什么 |
|---|---|
| 1 选择磁盘 | 扫 `/sys/block` 下的 `sd*`/`vd*`，显示容量，↑↓ 选择；小于 512 MB 的盘会拒绝 |
| 2 安装方式 | 典型 / 便携 / 袖珍，↑↓ 切换，页面写明各自装什么 |
| 3 设置密码 | 这台机器开机时用的密码，至少 4 位，输两次 |
| 4 确认 | 列出磁盘、方式、分区方案、引导方式、密码状态、预计占用 |
| 5 安装 | 六步：写引导记录 → 建 ext2 → 复制内核与 initramfs → 展开系统文件 → 安装组件与账户 → 写配置 |
| 6 完成 | Enter 重启，或 Esc 继续用光盘系统 |

写到盘上的东西：

| 位置 | 内容 |
|---|---|
| LBA 0 | GRUB `boot.img`（前 446 字节）+ 自己拼的 MBR 分区表 |
| LBA 1..346 | `core.img`，内嵌 `biosdisk/part_msdos/ext2/normal/linux/all_video/gfxterm/gfxmenu/png/font`，prefix 固定 `(hd0,msdos1)/boot/grub` |
| LBA 2048.. | ext2 分区，**整棵系统树**：`/init`、`/bin`、`/usr`、`/etc`、`/lib`、`/var`、`/repo`，外加 `/boot/vmlinuz`、`/boot/initramfs.cpio.gz`、GRUB 主题与配置 |

关键是最后一行：根不再是内存里的 initramfs。安装器把光盘上的
`initramfs.cpio.gz` 展开到 ext2，写一个 `/etc/lyra/root` 标记；GRUB 的内核行
多了 `lyra.root=auto`。开机时 initramfs 里的 init 只做引导：加载磁盘模块、
按标记找到分区、`mount`、`switch_root`，然后把 PID 1 交给硬盘上的
`/init --rooted`。从那一刻起 `/` 是 ext2，`lyrapkg install`、改 `/etc`、
存文件，重启都还在。

Live 光盘不传 `lyra.root=`，所以它永远不会去碰机器上的硬盘，也不会误入别人
装好的系统。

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
        Linux lyra 7.3.6-arch1-1 #1 SMP PREEMPT_DYNAMIC Sat, 28 Nov 2026 10:12:04 +0000 x86_64 GNU/Linux

stable  lyra:/# uname -a
        Linux lyra 6.18.65-1-lts #1 SMP PREEMPT_DYNAMIC Sat, 28 Nov 2026 10:14:22 +0000 x86_64 GNU/Linux

minimal lyra:/# uname -a
        Linux lyra 6.18.63 #2 SMP Sat Nov 28 14:36:55 CST 2026 x86_64 GNU/Linux
```

网络是 DHCP 拿的，不是写死的：

```
lyra[  5.96]: dhcp eth0 10.0.2.15 router 10.0.2.2 dns 10.0.2.3
lyra:/# ip -4 addr show eth0
    inet 10.0.2.15/24 scope global eth0
```

终端里的中文是点阵直出的，不是贴图：

```
lyra:/# cat /etc/welcome.txt
欢迎使用 Lyra 1.3。

这个终端现在能显示中文：GB2312 一级字库，16×17 点阵，一个汉字占两格。
```

三个分支的网络都实测过：`ping -c 2 10.0.2.2` 收到 2/2 回复，`nslookup example.com`
解析出 IPv4 与 IPv6 地址。minimal 用的是内建 e1000，不加载任何模块。

UEFI 两条路都实测过（QEMU + OVMF）：

```
UEFI 关 Secure Boot    shim → GRUB → 7.3.6，1024×768 登录页
UEFI 开 Secure Boot    未注册证书：error: bad shim signature（预期）
UEFI 开 + db 有证书    shim → GRUB → 内核，全程无提示
minimal + Secure Boot  6.18.63，同样通过
```

两环签名是链上自带的：shim 的签名者 `CN=Microsoft Corporation UEFI CA 2011`，
GRUB 的是 `CN=Canonical Ltd. Secure Boot Signing (2022 v1)`；内核的是
`CN=Lyra Secure Boot Signing`。

开机时序是量出来的，不是估的——`/proc/uptime` 每一行都打到串口：

```
init 拿到 framebuffer   1.13 s
logo 上屏               1.16 s
登录页可以输入           2.5 s
```

这里的时间都是内核计时；加上固件和 GRUB 菜单的 2 秒，QEMU 里从加电到能敲键盘约 5 秒。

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

三个分支都跑完了完整安装，装好的盘拔掉光盘能自己起来（内核分别是 7.3.6-arch1-1、
6.18.65-1-lts、6.18.63）。

组件系统是三种安装方式各跑了一遍的：

```
典型   便携安装之外再加 sqlite 和 tcc，装完 lyrapkg list 五个都标 [installed]
便携   lyrapkg list -> nano [installed] lua [installed] dropbear [installed]
                    sqlite / tcc 未安装，nano --version 在硬盘系统上可用
袖珍   第一次打开目录五项全是"未安装"；选中 nano 回车，从 10.0.2.2:8000
       下载 275 KB、校验、解包，退出目录后 `nano --version` 直接能用
```

1.3 起袖珍安装也把 `/repo` 复制到磁盘，所以三种方式都能断网继续装；差别只是
初始装不装包，不再是“有没有仓库”。

1.3 的持久化实测：

```
装好的盘  lyrapkg remove nano -> sync -> 重启 -> ls /bin/nano
          ls: /bin/nano: No such file or directory
          lyrapkg install nano -> 重启 -> /bin/nano 存在

Live     没有登录页，启动 3 秒进桌面；组件目录顶部写 "Live 会话"

安装     BIOS 与 UEFI 各装一遍 2 GB 空盘，重启后都停在登录页，
         输安装时设的密码进桌面
```

组件目录 `store.png`、装好之后的 `store-installed.png`、安装方式页 `install-mode.png`、
便携安装后的硬盘系统 `install-portable-boot.png`。

1.3 的截图在 `shots/1.3/`：Live 桌面（没有登录页）`01-live-desktop.png`、
Live 里的组件目录窗口 `02-store-live.png`、安装器密码页 `03-install-password.png`、
确认页 `04-install-confirm.png`、装好之后的登录页 `05-installed-login.png`、
已安装系统里的组件目录 `06-installed-store.png`、首次启动的 MOK 菜单 `07-mok.png`、
装好之后的桌面 `08-installed-desktop.png`。

1.3.1 的组件任务截图在 `shots/1.3.1/`：Live 目录里的“待安装”`01-live-queue.png`、
方式页的任务提示 `02-mode-queue.png`、确认页的“组件任务”`03-confirm-queue.png`、
袖珍安装后硬盘上的 nano `04-installed-nano.png`。

1.4 的截图在 `shots/1.4/`：桌面图标与眼睛 `01-desktop.png`、
文件管理器的主目录与位置栏 `02-fm-home.png`、侧栏里的光盘 `03-fm-cd.png`。

1.4.1 的小组件截图在 `shots/1.4.1/`：拖到中间的 `01-widget-dragged.png`、
小组件面板 `02-widget-panel.png`、关掉之后 `03-widget-off.png`、
再打开 `04-widget-back.png`。

截图在 `shots/`：GRUB 菜单 `grub-theme.png`、开机 logo `boot.png`、缩小左滑的中途 `boot-handoff.png`、
装好之后硬盘系统的登录页（密码是安装时设的）`login.png`、输入中的 `login-typed.png`、
终端里的中文 `terminal-cjk.png`，
framebuffer 桌面（`minimal` 登录后就是它，`latest`/`stable` 按 `F1` 退出 X 后回到它）
`latest.png`、`stable.png`、`minimal.png`；X 桌面 `x11-desktop.png`，dock 上的
放大 `x11-wm.png`，窗口从图标长出来的十二帧 `x11-open.gif`，标志的 1× 与放大
`logo-closeup.png`，安装器的四步 `install-pick.png`、`install-confirm.png`、
`install-progress.png`、`install-done.png`，装好后从硬盘启动的 `install-boot.png`，
网络实测 `minimal-net.png`，HTTPS 实测 `minimal-https.png`，以及带主题的 GRUB 菜单
`grub-theme.png`。

MOK 首次启动的菜单在 `shots/1.1/05-mok.png`。

1.2 的截图在 `shots/1.2/`：程序屋 `01-launchpad.png`、空状态 `02-launchpad-empty.png`、
nano 在 Lyra 终端里 `03-nano.png`、F5 关动画 `04-anim-off.png`、X 桌面 `05-desktop.png`。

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

- 磁盘：IDE/SATA（`ata_piix`、`ahci`、各种 PATA）、NVMe（含 Intel VMD）、
  USB 存储/`uas`、SD 卡读卡器（`sdhci*`、`rtsx*`）都认；`megaraid_sas`、
  `mpt3sas`、`aacraid`、`hpsa`、`smartpqi` 几张常见 RAID 卡也带了。没有 iSCSI
- 输入：PS/2、USB HID、I2C-HID 触摸板。手势和多点触控没有用户态支持
- 网络：几十种有线网卡（Intel、Realtek、Broadcom、Atheros、Marvell、VIA、SiS）
  加 USB 网卡（r8152、ax88179、asix、cdc_ether/ncm）和虚拟机的 virtio-net /
  vmxnet3 / hv_netvsc。没有无线（没固件、没 wpa_supplicant）、没有蓝牙
- 显示：framebuffer 来自 simpledrm/efifb，X 用 `modesetting`，virtio-gpu 会
  加载并把分辨率调起来。PCI 显卡的 DRM 驱动（i915/amdgpu/radeon/nouveau/...）
  随盘携带但默认不自动加载——探测失败会带走 framebuffer；没有 GPU 固件，
  没有 3D，没有硬件视频解码。framebuffer 支持 16 / 24 / 32 bpp
- **没有 udev**：模块在启动时按设备的 modalias 加载，开机之后插上的 U 盘、网卡、
  键鼠不会被认出来，要重启；开机前就插好的 U 盘由预载的 usb-storage 接住
- `minimal` 没有模块支持，驱动全内建；内核有 SMP 和 ACPI，但没有 X11 层

**系统**：

- 从光盘跑时 initramfs 全在内存里，组件目录装的东西重启即还原（页面顶部会写明
  `Live 会话`）；装到硬盘后根在 ext2 上，组件、密码、`/etc` 的改动都持久化
- 终端能显示 UTF-8 中文（GB2312 一级 3755 字 + 符号），生僻字是空白；
  没有输入法，中文只能看不能打
- X 里的 `xterm` 只有 ASCII 点阵字体，中文会显示成乱码——中文只在 Lyra
  自己的终端里成立
- 组件按 x86_64 + musl 静态编译，换架构要重编；没有签名，只有 sha256
- 单一用户 `lyra`，密码保护登录页（sha256），不是完整的账户与权限系统；
  改密码要删 `/etc/lyra/shadow` 再重启
- **Secure Boot 要确认一次**：用的是 Ubuntu 的微软签名 shim，它只接受
  Canonical 的 GRUB；Lyra 签的内核要等 `lyra.cer` 进了 db/MOK 才放行。
  安装器已经把请求排好，重启后选一次 Enroll MOK 即可；没有微软签发的自有
  shim，这是硬约束
- Secure Boot 下 GRUB 是 Canonical 的 2.12；主题、配置、内核是 Lyra 的，
  引导器本身不是我们编的
- 没有合成器：窗口不能半透明，也没有阴影
- `Ctrl+Alt+F1` / `Ctrl+Alt+F2` 在 X 与 framebuffer 桌面之间切 VT，这是
  Xorg 自带的行为，不是我们配的

## 致谢

Lyra 自己的代码量很小，站着的地方全是别人的肩膀：

- **Linux**：内核、驱动、网络栈、文件系统。没有 Linus 和几千个内核维护者，
  这个项目连"启动"这一步都过不去。
- **BusyBox**：`sh`、`ls`、`mount`、`cpio`、`gzip` 这些每天要用的东西，
  以及安装器里那条 `tar | cpio | gzip` 的组件打包流水线。
- **GNU GRUB**：BIOS 与 UEFI 两条引导路径，还有 `search --file` 找根的办法。
- **X.Org 与 xterm**：X 服务器、libX11、xeyes。窗口管理器和文件管理器是我们自己
  画的，但把像素送到屏幕上的还是它们。
- **Arch Linux**：`latest` / `stable` 的内核与模块是 Arch 官方二进制，一行没改。
- **Microsoft**：UEFI CA 给 Ubuntu 的 shim 签了名——第一跳的信任是微软的证书在担保。
  没有它，Secure Boot 开着的机器连 shim 都不会执行，后面的内核再签也没用。
  顺带谢谢 UEFI 规范和 EDK2/OVMF，我们的 UEFI 测试全靠它。
- **Ubuntu / Canonical**：微软签名的 shim 和 Canonical 签名的 GRUB。没有这两环，
  Secure Boot 开着的机器根本不会看我们一眼。
- **mbedTLS**：`https` 客户端背后的 TLS。
- 以及所有把这些东西维护到今天的人。

脸是我们的，骨头是他们的。

## 许可

Lyra 自己的代码是 MIT，见 [`LICENSE`](LICENSE)；源文件头带
`SPDX-License-Identifier: MIT`。

**ISO 里每个程序都能追到一份源码。** 自研的二进制由 `src/` 与 `wm/` 下的文件
编译，第三方的给出版本、上游地址与许可证。逐二进制的对照表在
[`SOURCES.md`](SOURCES.md)，逐物品的许可证清单在 [`LICENSES.md`](LICENSES.md)，
第三方组件的说明在 [`THIRD-PARTY.md`](THIRD-PARTY.md)，许可证全文在
[`LICENSES/`](LICENSES/)。ISO 内的 `/usr/share/licenses/lyra/` 带有同一套文本。

桌面和小组件不是窗口管理器的“内部实现”——它们是 `wm/desk.c` 和
`wm/widgets.c`，各自可以单独阅读、单独改。dock、标题栏、窗口管理属于
`lyra-wm` 本体，源码在同一目录。

分发 ISO 时保留 `LICENSE`、`SOURCES.md`、`THIRD-PARTY.md` 与 `LICENSES/` 即可。

## 目录

```
lyra/
├── AGENTS.md           给接手仓库的 AI 的规范（动文件前先读）
├── docs/               决策记录、会话纪要；archive/ 是改名前的 weios
├── src/                init（PID 1）、安装器、组件目录、终端、fb、字体、图标
│   ├── boot.c          开机页、缩小左滑的转场、登录页与密码
│   ├── xorgconf.c      按 evdev capability 写 xorg.conf
│   ├── sha256.c        登录页用的那一个哈希
│   ├── font_cjk.c      终端中文字库（gen-term-cjk.py 生成）
│   ├── keymap.c        US 键位表（终端与登录框共用）
│   ├── store.c         组件目录页（P 键），条目来自仓库索引
│   └── lyrapkg          命令行组件安装器（装进 /bin）
├── wm/
│   ├── lyra-wm.c       窗口管理器：dock、标题栏、窗口管理、动画
│   ├── desk.c          桌面图标：主目录 / 桌面 / 文件系统 / 光盘 + ~/Desktop
│   ├── widgets.c       桌面小组件：眼睛、开关面板、拖动、位置持久化
│   └── lyra-fm.c       文件管理器；lyra-term / lyra-store / lyra-install 同目录
├── variants/           三个分支的变量：内核、字体档、是否带 X11、ISO 名
├── boot/grub/          grub.cfg 模板（@TITLE@ 由构建替换）与 themes/lyra 皮肤
├── keys/               Secure Boot 密钥与证书（lyra.key 不进 git）
├── vendor/             预编译内核与模块（fetch-kernels.sh 获取）
│   ├── efi/            shim + GRUB + MokManager（fetch-efi.sh 获取）
│   ├── latest/         vmlinuz + 194 个模块（7.3.7）
│   ├── stable/         vmlinuz + 196 个模块（6.18.67-lts）
│   ├── minimal/        bzImage（自建，SMP + ACPI + USB）
│   └── ca-certificates.crt  HTTPS 用的 Mozilla 根证书
├── repo/               组件仓库：index + pkgs/*.tar.gz（build-components.sh 生成）
├── tools/              build.sh / build-kernel.sh / build-components.sh
│                       fetch-kernels.sh / extract-modules.py / fetch-x11.sh
│                       fetch-efi.sh / gen-keys.sh
│                       gen-term-cjk.py / x11-pkgs.txt（钉死 URL 与 sha256）
├── shots/              实测截图
├── LICENSE             MIT（Lyra 自己的代码）
├── LICENSES.md         逐物品的许可证清单（代码、字库、ISO、组件）
├── SOURCES.md          程序 → 源码；第三方给上游地址与版本
├── THIRD-PARTY.md      内核、BusyBox、GRUB、组件包的许可证与源码地址
├── LICENSES/           各许可证全文
└── lyra-*.iso        三个分支的可启动镜像
```
