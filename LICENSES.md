# 许可证清单

这份文件回答一个问题：**仓库里和 ISO 里的每样东西，用的是什么许可证，
版权是谁的。** 许可证全文在 `LICENSES/`，逐二进制的源码对照在 `SOURCES.md`。

## 一句话

| 类别 | 许可证 |
|---|---|
| Lyra 自研代码（`src/`、`wm/`、`tools/`、文档、截图） | **MIT** |
| 字库数据（`src/font_data.c`、`src/font_cjk.c`） | **SIL OFL 1.1**（Noto 衍生） |
| GRUB 主题位图 | **MIT**（脚本自绘） |
| GRUB 主题字体（`.pf2`） | **SIL OFL 1.1**（Noto 子集） |
| ISO 里的第三方程序 | 各自，见下表 |

## 仓库里跟踪的东西

| 物品 | 许可证 | 版权 / 来源 |
|---|---|---|
| `src/*.c` `src/*.h`（除字库数据） | MIT | Lyra contributors，2026 |
| `wm/*.c` `wm/*.h` | MIT | Lyra contributors，2026 |
| `tools/*.sh` `tools/*.py` | MIT | Lyra contributors，2026 |
| `src/font_data.c` `src/font_data.h` | OFL-1.1 | 由 Noto Sans / Noto Sans Mono 渲染，© 2010-2012 Google |
| `src/font_cjk.c` `src/font_cjk.h` | OFL-1.1 | 由 Noto Sans CJK SC 渲染，© 2010-2012 Google |
| `src/icons_data.c` | MIT | 手绘图标路径（文件头旧注释提到的 `genicons.py` 不存在，以此文件为准） |
| `boot/grub/themes/lyra/*.png` | MIT | `tools/gen-grub-theme.py` 自绘 |
| `boot/grub/themes/lyra/*.pf2` | OFL-1.1 | `tools/gen-grub-fonts.sh` 从 Noto Sans / Bold 取 ASCII 子集 |
| `boot/grub/themes/lyra/theme.txt` `boot/grub/grub.cfg` | MIT | Lyra contributors |
| `boot/grub/grub.cfg` 里的内核命令行 | MIT | 同上 |
| `shots/*.png` | MIT | 本项目界面截图，无第三方素材 |
| `docs/` `README.md` `AGENTS.md` `SOURCES.md` `THIRD-PARTY.md` | MIT | Lyra contributors |
| `keys/lyra.cer` | 无版权（公钥证书） | `tools/gen-keys.sh` 自签；`lyra.key` 不入库 |
| `LICENSE` `LICENSES/*` | 各自许可证原文 | — |

## ISO（Release 里的三个镜像）

自研的九个二进制是 MIT：`/init`、`lyra-wm`、`lyra-fm`、`lyra-term`、
`lyra-store`、`lyra-install`、`https`、`lyrapkg`、`wget`（脚本）。

第三方：

| 组件 | 版本 | 许可证 | 版权 / 来源 |
|---|---|---|---|
| BusyBox | 1.36.1-6ubuntu3.1 | GPL-2.0 | © BusyBox contributors，Ubuntu 24.04 包 |
| Linux（latest / stable） | 7.3.6-arch1-1 / 6.18.65-1-lts | GPL-2.0 | © Linus Torvalds 与内核贡献者，Arch 官方包 |
| Linux（minimal） | 6.18.63 | GPL-2.0 | 同上，`tools/build-kernel.sh` 自编 |
| GRUB | 2.12 | GPL-3.0-or-later | © Free Software Foundation |
| shim / MokManager | 15.8 | BSD-2-Clause | © Red Hat，Ubuntu 签名 |
| X.Org Server | 21.1.12 | MIT | © X.Org Foundation |
| libX11 / libxcb / libXext 等 | 见包清单 | MIT | © X.Org Foundation |
| xterm | 390 | MIT | © Thomas E. Dickey |
| xeyes | 1.3.0 | MIT | © X.Org Foundation |
| xkbcomp | 1.4.6 | MIT | © X.Org Foundation |
| glibc | 2.39 | LGPL-2.1-or-later | © Free Software Foundation |
| mbedTLS | 3.x，静态链接进 `/bin/https` | Apache-2.0 | © ARM Limited |
| Mozilla CA 证书库 | 2024 | MPL-2.0 | © Mozilla Contributors |
| freetype | 2.13.2 | FTL / GPL-2.0 | © The FreeType Project |
| fontconfig | 2.15.0 | MIT-like | © Keith Packard |
| libpng | 1.6.43 | libpng-2.0 | © PNG Reference Library authors |
| zlib | 1.3 | Zlib | © Jean-loup Gailly, Mark Adler |
| expat | 2.6.1 | MIT | © Expat authors |
| dbus | 1.14.10 | AFL-2.1 / GPL-2.0+ | © freedesktop.org |
| 其余 X11 依赖 | 见 `tools/x11-pkgs.txt` | 见 Ubuntu 包内 `copyright` | Ubuntu 24.04 官方包，135 个 |

可安装组件（`repo/pkgs/`）：

| 组件 | 版本 | 许可证 |
|---|---|---|
| nano | 8.2 | GPL-3.0-or-later |
| Lua | 5.4.7 | MIT |
| SQLite | 3.46.1 | Public domain |
| TCC | 0.9.27 | LGPL-2.1 |
| dropbear | 2024.86 | MIT |

## 分发时我们做了什么

1. **ISO 里带许可证。** 从 1.4.3 起，`/usr/share/licenses/lyra/` 下有
   `LICENSE`、`LICENSES/*.txt`、`THIRD-PARTY.md`、`SOURCES.md`。
   MIT / BSD / Apache-2.0 要求随附版权与许可声明，OFL 要求随附许可证，
   都在这里。
2. **GPL 的源码。** BusyBox、Linux、GRUB 都是 GPL。源码位置：
   - BusyBox：Ubuntu `busybox` 源码包（版本 `1:1.36.1-6ubuntu3.1`）
   - Linux：Arch 的 `linux` / `linux-lts` 包源码，或 kernel.org 的 6.18.63
   - GRUB：Ubuntu `grub2` 源码包，版本 2.12
   构建参数在 `tools/build.sh`、`tools/build-kernel.sh` 里。
   如需书面要约，请在 <https://github.com/xiaowu152/lyra/issues> 提出，
   作者承诺自该 ISO 发布之日起三年内提供对应源码。
3. **字体的版权。** 字库和 `.pf2` 都保留了 Noto 的版权声明与 OFL 全文，
   衍生字体没有使用 Noto 的 Reserved Font Name（内部名字是 `g_font_*` /
   `Lyra *`）。

## 兼容性检查

- MIT 的自研二进制**动态**链接 LGPL 的 glibc：LGPL-2.1 §6 允许，不构成衍生作品。
- `/bin/https` **静态**链接 Apache-2.0 的 mbedTLS：Apache-2.0 允许静态链接，
  义务是保留许可证与版权声明，已在 ISO 内附。
- 自研代码不链接任何 GPL 库。BusyBox、Linux、GRUB 都是独立程序，GPL 的
  传染性不跨越进程边界。
- OFL 的字库数据嵌进 MIT 的二进制：OFL 允许把字体嵌入/随软件分发，
  只要求字体本身（含衍生位图）继续用 OFL，并保留声明。已满足。
- GRUB 主题的位图是自绘，不含第三方素材。

## 已知的边界

- X11 层的 135 个 Ubuntu 包，ISO 内**没有**逐包的 `/usr/share/doc/*/copyright`。
  这些包的许可证与版权以 Ubuntu archive 中对应包的 `copyright` 文件为准，
  包名、版本、URL、sha256 在 `tools/x11-pkgs.txt`。如果要做到逐包随附，
  在 `tools/fetch-x11.sh` 的解包步骤里把 `usr/share/doc/*/copyright` 一并
  拷进 `vendor/x11` 即可，ISO 会多出约 1 MB。
- `keys/lyra.key`（私钥）不在仓库里，也不在任何 ISO 里；只有公钥证书
  `lyra.cer` 随盘分发。
- 截图包含的是本项目界面，没有第三方图标或壁纸。
