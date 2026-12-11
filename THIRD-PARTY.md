# 第三方组件

Lyra 自己的代码（`src/`、`wm/`、`tools/`）是 MIT，见 `LICENSE`。
但每个 ISO 里都打包了别人的东西，它们各有各的许可证。这份文件把它们列全，
包括从哪里拿到对应源码——分发二进制时这是义务，不是客套。

逐二进制的对照表在 **[SOURCES.md](SOURCES.md)**：每个程序由哪些 `.c` 编译、
第三方二进制来自哪个上游包、版本与地址。许可证全文在 `LICENSES/`。

## ISO 里有什么

| 组件 | 版本 | 许可证 | 源码 |
|---|---|---|---|
| Linux（latest） | 7.3.6-arch1-1 | GPL-2.0 | <https://archlinux.org/packages/core/x86_64/linux/> |
| Linux（stable） | 6.18.65-1-lts | GPL-2.0 | <https://archlinux.org/packages/core/x86_64/linux-lts/> |
| Linux（minimal） | 6.18.63 | GPL-2.0 | <https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.18.63.tar.xz> |
| BusyBox | 1.36.1 | GPL-2.0 | <https://busybox.net/downloads/busybox-1.36.1.tar.bz2> |
| GRUB（BIOS 与 UEFI） | 2.12 | GPL-3.0-or-later | <https://ftp.gnu.org/gnu/grub/grub-2.12.tar.xz> |
| shim（微软签名） | 15.8 | BSD-2-Clause | <https://github.com/rhboot/shim> |
| MokManager（mmx64.efi） | 15.8 | BSD-2-Clause | 同上 |
| X.Org Server | 21.1 | MIT / X11 | <https://www.x.org/releases/> |
| libX11 | 1.8.7 | MIT / X11 | <https://gitlab.freedesktop.org/xorg/lib/libx11> |
| xterm | 390 | MIT / X11 | <https://invisible-island.net/xterm/> |
| xeyes | 1.3.0 | MIT / X11 | <https://gitlab.freedesktop.org/xorg/app/xeyes> |
| xkbcomp | 1.4.6 | MIT / X11 | <https://gitlab.freedesktop.org/xorg/app/xkbcomp> |
| glibc（仅 X11 层） | 2.39 | LGPL-2.1-or-later | <https://www.gnu.org/software/libc/> |
| mbedTLS | 3.x（系统库） | Apache-2.0 | <https://github.com/Mbed-TLS/mbedtls> |
| Mozilla CA 证书库 | 2024 | MPL-2.0 | <https://curl.se/ca/cacert.pem> |

`latest` 与 `stable` 的内核是 Arch 官方二进制包，没有修改，`uname -a` 里就是
Arch 自己的编译时间。`minimal` 的内核由 `tools/build-kernel.sh` 从上游源码构建，
构建参数在脚本里逐项列出（`make tinyconfig` 起手，开了哪些选项见 README）。

## 可安装组件

这些不在系统本体里，只在 `repo/` 的组件包中，装上才有。

| 组件 | 版本 | 许可证 | 源码 |
|---|---|---|---|
| nano | 8.2 | GPL-3.0-or-later | <https://www.nano-editor.org/download.php> |
| Lua | 5.4.7 | MIT | <https://www.lua.org/ftp/lua-5.4.7.tar.gz> |
| SQLite | 3.46.1 | Public domain | <https://sqlite.org/download.html> |
| TCC | 0.9.27 | LGPL-2.1 | <https://repo.or.cz/tinycc.git> |
| dropbear | 2024.86 | MIT | <https://matt.ucc.asn.au/dropbear/releases/> |

每个包都按 x86_64 + musl 静态链接重编过。`tools/build-components.sh` 里写着
每个组件的下载地址、版本和编译参数，是这些二进制对应的构建配方。

## 字库

`src/font_data.c` 是把 Noto 字形渲染成 4-bit 灰度位图后的结果，
源字体为 Noto Sans CJK SC、Noto Sans、Noto Sans Mono，
三者都是 SIL Open Font License 1.1（<https://scripts.sil.org/OFL>）。

OFL 允许嵌入与再分发；位图不是字体软件本身，因此不受 Reserved Font Name
条款约束。这里保留署名是出于尊重，也是为了让下游知道字形的来源。

## GPL 源码怎么拿

上面每个 GPL 组件的「源码」一列就是官方上游地址，版本与 ISO 内二进制一致。
如果某个地址失效，或者你需要一份与特定 ISO 完全对应的源码归档，
开一个 issue，我会把对应版本的源码打包提供。

分发 Lyra 的 ISO 时，请原样保留本文件与 `LICENSE`。
