# Lyra 1.2

1.2 只解决一件事：**装完的程序，得能打开。**

## 程序屋

1.1 的组件目录能下载、校验、解包、写进 `/bin`，然后呢？没有然后。用户装完 nano，
屏幕上只有一句"已安装"，想用还得退出目录、回终端、敲名字。整条价值链断在最后一步。

1.2 加了程序屋（`A` 键 / dock 最左格）：

- 数据源是 `/usr/share/app/*.entry`，`lyrapkg` 安装时写、卸载时删
- 分 `gui` / `tui` / `cli` 三类，判据是"有没有自己的界面"
- `tui` 用 `forkpty` 跑在自绘终端里，不切 VT；退出只擦程序屋那块，不整页重画
- dock 第五格（最左）是入口；`minimal` 也补了鼠标左键，不再只是装饰

## 终端

`term.c` 从"能跑 shell"补成"能跑 curses"：CSI 参数、CUP、CU*/ED/EL 带参、
SGR 反显与粗体、备用屏、光标显隐、延迟换行、格子属性、宽字符定位、区域滚动，
以及 VPA/CHA（nano 靠这两个定位）。`nano` 能打开、编辑、保存、退出，`top` 能刷新。

## 版本与文档

- 版本号收进 `VERSION`，`build.sh`、`boot.c`、`installer.c`、`variants/*.mk` 都从它读
- `THIRD-PARTY.md` 补齐 Xorg、libX11、xterm、glibc、shim、MokManager
- README 的数字按实测重写；同一份文档里 ACPI/SMP 两个结论的矛盾清掉

## 动画

`F5` 关动画：所有 duration 归零、弹簧直接到位、程序屋滑入变成立即出现。
状态写 `/etc/lyra/anim`，重启保持。无 KVM 的 QEMU 上第一次启动会提示一次，不自动关。
