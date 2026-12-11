# 源码对照表

ISO 里每一个程序，都能追到一份源码。这张表是索引：自研的在 `src/` 和 `wm/`，
第三方的给出上游项目、版本和源码地址；许可证全文在 `LICENSES/`。

原则只有一条：**仓库里不出现没有源码的二进制**。第三方的二进制要么由
`tools/fetch-*.sh` 从上游发行版取（版本与校验和固定），要么由 `tools/build-*.sh`
从上游源码编（配置写在脚本里）。自研的每一个可执行文件都由下表的源文件编译，
`Makefile` 里可以逐行对上。

## 自研程序

全部以 MIT 发布（`LICENSES/MIT.txt`），源文件头带
`SPDX-License-Identifier: MIT`。

| 程序 | 源码 |
|---|---|
| `/init`（PID 1、framebuffer 桌面、安装器与组件目录的 fb 版） | `src/init.c` `src/boot.c` `src/installer.c` `src/store.c` `src/term.c` `src/keymap.c` `src/appgrid.c` `src/appgrid_fb.c` `src/fb.c` `src/mouse.c` `src/icons.c` `src/font.c` `src/sha256.c` `src/xorgconf.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/usr/bin/lyra-wm` | `wm/lyra-wm.c` `wm/desk.c` `wm/widgets.c` `wm/wm.h` `src/appgrid.c` `src/fb.c` `src/font.c` `src/icons.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/usr/bin/lyra-fm` | `wm/lyra-fm.c` `src/fb.c` `src/font.c` `src/icons.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/usr/bin/lyra-term` | `wm/lyra-term.c` `src/term.c` `src/keymap.c` `src/fb.c` `src/font.c` `src/icons.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/usr/bin/lyra-store` | `wm/lyra-store.c` `src/store.c` `src/xui.c` `src/fb.c` `src/font.c` `src/icons.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/usr/bin/lyra-install` | `wm/lyra-install.c` `src/installer.c` `src/keymap.c` `src/sha256.c` `src/xui.c` `src/fb.c` `src/font.c` `src/icons.c` `src/font_data.c` `src/font_cjk.c` `src/icons_data.c` |
| `/bin/https` | `src/https.c`（链接 mbedTLS） |
| `/bin/lyrapkg` | `src/lyrapkg`（POSIX shell） |
| `/bin/wget` | `tools/build.sh` 里的 wrapper：`https://` 交给 `/bin/https`，其余走 busybox |

### 桌面本身也是源码

桌面不是一张壁纸，是三个可以单独阅读的模块：

| 界面 | 源码 | 说明 |
|---|---|---|
| 桌面图标、双击打开 | `wm/desk.c` | 主目录 / 桌面 / 文件系统 / 光盘 + `~/Desktop` |
| 桌面小组件（眼睛）、开关面板、拖动 | `wm/widgets.c` | `widgets[]` 一张表，加组件加一行 |
| 启动器（程序屋） | `src/appgrid.c` `src/appgrid_fb.c` | X 版与 framebuffer 版共用一套布局 |
| dock、标题栏、窗口管理、动画 | `wm/lyra-wm.c` | wm 本体 |

如果你在找“dock 是哪个程序”：它不是独立进程，是 `lyra-wm` 的一块画布，
源码就是 `wm/lyra-wm.c` 里的 `draw_dock()` / `dock_click()`。

## 第三方程序

| 程序 / 文件 | 项目 | 版本 | 许可证 | 源码 |
|---|---|---|---|---|
| `/bin/busybox` 及 300 多个命令 | BusyBox | 1.36.1 | GPL-2.0 | <https://busybox.net/downloads/busybox-1.36.1.tar.bz2> |
| `/usr/bin/xterm` | xterm | 390 | MIT | <https://invisible-island.net/xterm/xterm.tar.gz> |
| `/usr/bin/xeyes` | X.Org x11-apps | 7.7+11（xeyes 1.3.0） | MIT | <https://gitlab.freedesktop.org/xorg/app/xeyes> |
| `/usr/bin/xkbcomp` | xkbcomp | 1.4.6 | MIT | <https://gitlab.freedesktop.org/xorg/app/xkbcomp> |
| `/usr/lib/xorg/Xorg` | X.Org Server | 21.1.12 | MIT | <https://gitlab.freedesktop.org/xorg/xserver> |
| `libX11.so.6` 等 X 库 | libX11 / libxcb / libXext … | 见包清单 | MIT | <https://gitlab.freedesktop.org/xorg/lib> |
| `/lib/libc.so.6`、`ld-linux-x86-64.so.2` | glibc | 2.39 | LGPL-2.1-or-later | <https://ftp.gnu.org/gnu/glibc/glibc-2.39.tar.xz> |
| `/boot/vmlinuz`（latest） | Linux（Arch 官方包） | 7.3.6-arch1-1 | GPL-2.0 | <https://archlinux.org/packages/core/x86_64/linux/> |
| `/boot/vmlinuz`（stable） | Linux（Arch 官方包） | 6.18.65-1-lts | GPL-2.0 | <https://archlinux.org/packages/core/x86_64/linux-lts/> |
| `/boot/vmlinuz`（minimal） | Linux（自编） | 6.18.63 | GPL-2.0 | <https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.63.tar.xz> |
| `/lib/*.ko` | Linux 模块 | 同上 | GPL-2.0 | 同上 |
| GRUB（BIOS 与 UEFI 引导） | GNU GRUB | 2.12 | GPL-3.0-or-later | <https://ftp.gnu.org/gnu/grub/grub-2.12.tar.xz> |
| `BOOTX64.EFI`（微软签名） | shim | 15.8 | BSD-2-Clause | <https://github.com/rhboot/shim> |
| `mmx64.efi` | MokManager（shim 15.8） | 15.8 | BSD-2-Clause | 同上 |
| `/etc/ssl/certs/ca-certificates.crt` | Mozilla CA 证书库 | 2024 版 | MPL-2.0 | <https://curl.se/ca/cacert.pem> |

**完整包清单**：X11 层的 135 个 Ubuntu 24.04 包（含版本、URL、sha256）在
`tools/x11-pkgs.txt`，由 `tools/fetch-x11.sh` 固定校验和取用。表中只列了主要
项目；`libfreetype`、`libfontconfig`、`libpng`、`libz`、`libdbus` 这些依赖
跟随对应的 Ubuntu 包，上游项目与许可证可在该清单的包名上查到。

## 可安装组件

不在系统本体里，只在 `repo/` 的组件包中；`tools/build-components.sh` 从上游
源码以 musl 静态重编，输出 `.lpkg`（tar.gz + `usr/share/lyrapkg/<name>.manifest`）。

| 组件 | 版本 | 许可证 | 源码 |
|---|---|---|---|
| nano | 8.2 | GPL-3.0-or-later | <https://www.nano-editor.org/download.php> |
| Lua | 5.4.7 | MIT | <https://www.lua.org/ftp/lua-5.4.7.tar.gz> |
| SQLite | 3.46.1 | Public domain | <https://sqlite.org/download.html> |
| TCC | 0.9.27 | LGPL-2.1 | <https://repo.or.cz/tinycc.git> |
| dropbear | 2024.86 | MIT | <https://matt.ucc.asn.au/dropbear/releases/> |

## 怎么自己核对

```sh
# 自研二进制由哪些源文件编译
make -n VARIANT=latest wm fm term xapps

# 第三方内核与 EFI 链的来源
sed -n 1,40p tools/fetch-kernels.sh
sed -n 1,40p tools/fetch-efi.sh

# X11 层每个包的版本、URL、校验和
cat tools/x11-pkgs.txt

# 许可证全文
ls LICENSES/
```

`vendor/` 里的东西都是上面这些脚本下载的结果，不是手放的二进制。仓库只
提交脚本和校验和；要重建，跑脚本。
