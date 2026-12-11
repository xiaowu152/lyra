# Lyra 1.4.3

许可证审计版。没有改界面，把“每样东西是什么许可证、版权是谁的”查清并补齐，
另外修掉两处来源说不清的文件。

## 补上的两个缺口

**字库是 Noto 的衍生。** `src/font_data.c`、`src/font_cjk.c` 里的字形来自
Noto Sans / Noto Sans Mono / Noto Sans CJK SC（© 2010-2012 Google），
是 **SIL OFL 1.1**。之前仓库只写了 MIT，等于漏掉了字体的许可证。
现在：

- `LICENSES/OFL-1.1.txt` 放了 OFL 全文和版权声明
- 生成文件头写明“derived from Noto, OFL-1.1”，生成脚本下次也会写
- `THIRD-PARTY.md` 的字库一节改成准确说法：OFL 把“改变格式”算作
  Modified Version，所以位图仍按 OFL 分发，保留版权、不用 Reserved Font Name

**GRUB 的 `.pf2` 没有生成脚本。** 三个字体文件一直以二进制提交，`theme.txt`
里却写着“由 build.sh 用 grub-mkfont 生成”——实际没有这一步，来源不可查。
现在 `tools/gen-grub-fonts.sh` 从 Noto Sans / Bold 取 ASCII 子集重新生成，
体积 3.4 KB → 3.3 / 2.5 / 6.8 KB，重新构建后 GRUB 菜单的标题、版本行、
菜单项都正常，没有豆腐块。

## ISO 里开始带许可证

从这一版起，每张盘的 `/usr/share/licenses/lyra/` 下有：

```
LICENSE           MIT
LICENSES.md       逐物品清单
THIRD-PARTY.md    第三方组件
SOURCES.md        程序 → 源码
MIT.txt GPL-2.0.txt GPL-3.0.txt LGPL-2.1.txt
Apache-2.0.txt MPL-2.0.txt BSD-2/3-Clause.txt OFL-1.1.txt
```

MIT / BSD / Apache-2.0 要求随附版权与许可声明，OFL 要求随附许可证，
GPL 要求源码或书面要约——文本都在这里，源码地址在 `SOURCES.md`。

## 逐项清单

新增 `LICENSES.md`：

| 类别 | 许可证 |
|---|---|
| `src/` `wm/` `tools/` 自研代码、文档、截图 | MIT |
| 字库数据、GRUB 主题字体 | OFL-1.1（Noto 衍生） |
| GRUB 主题位图 | MIT（脚本自绘） |
| BusyBox、Linux 内核 | GPL-2.0 |
| GRUB | GPL-3.0-or-later |
| shim / MokManager | BSD-2-Clause |
| Xorg、xterm、xeyes、xkbcomp、libX11 | MIT |
| glibc | LGPL-2.1-or-later |
| mbedTLS（静态进 `/bin/https`） | Apache-2.0 |
| Mozilla CA | MPL-2.0 |
| nano / Lua / SQLite / TCC / dropbear | GPL-3.0 / MIT / Public domain / LGPL-2.1 / MIT |

## 验证

- 三个分支重编；`dist/SHA256SUMS` 全过
- 解包 initramfs：`/usr/share/licenses/lyra/` 15 个文件都在
- QEMU：GRUB 菜单（新 pf2）与桌面截图都正常，中文字形无变化
- `https` 确认是静态链接，mbedTLS 的 Apache-2.0 义务因此成立并已随附
