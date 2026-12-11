# Lyra 1.4.2

这一版没有新界面。做的是把“系统里有哪些程序、每个程序的源码在哪”讲清楚，
并且把藏在窗口管理器里的两块桌面拆成独立源文件。

## 每个程序都有源码

新增 [`SOURCES.md`](SOURCES.md)：逐二进制的对照表。

自研部分列到源文件级，比如：

| 程序 | 源码 |
|---|---|
| `/init` | `src/init.c` `src/boot.c` `src/installer.c` `src/store.c` … |
| `/usr/bin/lyra-wm` | `wm/lyra-wm.c` `wm/desk.c` `wm/widgets.c` `src/appgrid.c` … |
| `/bin/https` | `src/https.c` |
| `/bin/lyrapkg` | `src/lyrapkg` |

第三方部分给项目、版本、许可证和上游地址：BusyBox 1.36.1、xterm 390、
X.Org Server 21.1.12、glibc 2.39、GRUB 2.12、shim 15.8、内核 7.3.6 /
6.18.65 / 6.18.63、mbedTLS、Mozilla CA。X11 层的 135 个 Ubuntu 包完整清单在
`tools/x11-pkgs.txt`，带 URL 和 sha256。

`LICENSES/` 新增 7 份许可证全文：MIT、GPL-2.0、GPL-3.0、LGPL-2.1、
Apache-2.0、MPL-2.0、BSD-2/3-Clause。自研源文件头统一加了
`SPDX-License-Identifier: MIT`，包括 `src/lyrapkg` 和 `tools/*.sh|py`。

## 从 wm 里抠出来的两块

`lyra-wm.c` 原来 1717 行，里面同时装着窗口管理和桌面。现在：

| 文件 | 行数 | 内容 |
|---|---|---|
| `wm/lyra-wm.c` | 1337 | dock、标题栏、窗口管理、动画、事件循环 |
| `wm/desk.c` | 136 | 桌面图标：主目录 / 桌面 / 文件系统 / 光盘 + `~/Desktop` |
| `wm/widgets.c` | 271 | 小组件表、开关面板、眼睛、拖动、配置读写 |
| `wm/wm.h` | 60 | 三者共享的画布原语、调色板、屏幕几何 |

拆分是纯搬移：算法、坐标、颜色一个没改。Xvfb 回归对比了拖动前后和面板开关
两帧，差异框与拆分前完全一致；拖动后的眼睛位置、`widgets.conf` 的写入
（`eyes 1 432 327`）也和之前一样。

dock 和标题栏没有拆：它们和窗口栈、动画、焦点耦合在一起，硬拆只会得到两个
互相 `extern` 的文件，不会更好读。它们就是 `lyra-wm` 本体。

## 验证

- `make VARIANT=latest wm` 无警告编译
- Xvfb：默认位置 → 拖到 (432,327) → 面板 Enter 关闭 → 重启 WM 状态回读
- 三个分支重编，`SHA256SUMS` 更新
- QEMU 冒烟：Live 桌面、拖动、面板开关
