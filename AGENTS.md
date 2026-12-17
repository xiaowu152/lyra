# AGENTS.md

给接手 Lyra 的 AI / 自动化流水线。**先读完再动文件。** 这份文档是约束，不是建议。

---

## 0. 项目是什么

Lyra 是一个自己画界面的小发行版。PID 1、登录页、桌面、窗口管理器、文件管理器、
安装器、组件目录、字体渲染，全是 `src/` 和 `wm/` 里的 C 代码；内核、BusyBox、
Xorg、GRUB 是别人的二进制。三个分支共用同一份源码，差异只在 `variants/*.mk`。

- `latest` — Arch 7.3.7 内核 + X11，约 87 MB（194 个模块）
- `stable` — Arch 6.18.67 LTS + X11，约 84 MB（196 个模块）
- `minimal` — 自建 6.18 tinyconfig，无 X，约 19 MB

**Live 与安装版的区别是根在哪。** Live 的 `/` 是 initramfs（内存），没有登录页。
组件目录也按根分：Live 里 Enter 只写 `/var/lib/lyrapkg/want`（任务清单），
安装器写盘时才解包；已安装系统里 Enter 才是立即 `lyrapkg install`。
**不要在 Live 里往 `/` 装东西**——那是内存。
安装版把整棵系统树解到 ext2，GRUB 传 `lyra.root=auto`，init 只做
挂载 + `switch_root`，真正的 PID 1 是硬盘上的 `/init --rooted`。任何“装完就丢”
的 bug，先问一句：这个写入落在哪个根上。

`docs/archive/weios-lweios/` 是改名前的记录：2026-11-09 从零写「weios」，中间叫过
Lweios / LOS，11-26 才定名 Lyra。那一段只作历史参考，里面的目标和约束不作数，
别拿旧规矩套新项目。

## 1. 三条硬约束

1. **不换骨头。** 内核、busybox、Xorg、GRUB、shim 都是上游的，我们只写"脸"和安装逻辑。
   不要提议"自己写内核/自己写 X"。唯一的例外是 `minimal` 的内核：它由
   `tools/build-kernel.sh` 从上游源码按 tinyconfig 构建，仍然不是我们写的。
2. **不扩大改动范围。** 用户说"文件管理器太黑"就只动文件管理器，不要顺手把全系统刷白。
   2026-12-06 干过一次，被要求整份回退，代价是两个提交和一次全量重编。
   改动前先问自己：这句话的主语是谁？
3. **不把秘密写进仓库。** `keys/*.key`、PAT、token 一律不进 git。聊天里出现过 token，
   就等于泄露，要提醒用户撤销。原始对话**可以**入库，但只能放在
   `docs/sessions/transcript/`，且必须先把 token 换成说明文字——仓库是公开的。

## 2. 用户偏好（从真实对话里总结，别当耳旁风）

- 中文，短句，先给结论。不要"首先/其次/综上所述"。
- 讨厌过度设计和不请自来的"优化"。他说的范围就是范围。
- 要实测证据：截图、串口日志、`sha256sum -c`。不接受"应该能行"。
- 会玩谐音梗（"没有文件管理器" = 软件很少），也会突然切技术问题；
  跟着他的节奏走，别硬拉回上一话题。
- 他骂"不符合人类审美"时，回退比解释有用。
- 不要碰他 GitHub 上的其他仓库，只碰 `xiaowu152/lyra`。

## 3. 构建与验证

```sh
VARIANT=latest tools/build.sh      # -> lyra-latest.iso（stable / minimal 同理）
make -s VARIANT=latest wm fm       # 只重编 WM 和文件管理器
make -s VARIANT=latest xapps       # 只重编 X 版组件目录与安装器
```

- 编译产物在 `build/$VARIANT/`，ISO 在仓库根目录，`dist/` 才是发布件（已 gitignore）。
- GUI 快速迭代可以不开 QEMU：`Xvfb :99` + `build/latest/lyra-wm` + `lyra-fm`，
  `import -window root` 截图。wm/fm 是普通 X 客户端。
- 整机验证用 QEMU：`tools/shot.sh` 起 BIOS 盘；UEFI 用 OVMF pflash
  （`/usr/share/OVMF/OVMF_CODE_4M.fd` + 自己的 VARS 副本），Secure Boot 用 `.ms.fd` 变量。
- 装盘自动化脚本目前在 `/tmp`（test-uefi-install2.py 一类），没进仓库。
  1.3 起 Live 不再有登录页：等 `desktop revealed` → `F4` 进 X 安装器 →
  回车（选盘）→ 回车（方式）→ 输两次密码 → 回车（确认）→ 回车（开始）。
  串口里出现 `lyra: install done` 就是写完了。
- 关闭 QEMU 用 `-monitor` 的 `quit`，别 SIGTERM：OVMF 的变量写入是
  fault-tolerant 事务，硬杀会让下一次启动看到回滚状态，白白怀疑代码。

## 4. 代码地图

| 文件 | 职责 |
|---|---|
| `src/init.c` | PID 1：挂载、模块、DHCP、登录后进 X、framebuffer 桌面、终端 |
| `src/boot.c` | 开机 logo、缩小左滑转场、登录页与密码 |
| `src/installer.c` | 安装器：GPT/FAT32/ESP/ext2/grub.cfg/MOK 排队 |
| `src/store.c` | 组件目录；X 版由 `wm/lyra-store.c` 包一层 |
| `src/xui.c` | 把 g_fb 指到 XImage、把 X 按键翻成 KEY_*；store/installer 共用 |
| `wm/lyra-store.c` | `lyra-store`，组件目录的 X 窗口 |
| `wm/lyra-install.c` | `lyra-install`，安装器的 X 窗口 |
| `src/term.c` | ANSI 子集终端；只支持单色前景 |
| `src/fb.c` `font.c` `icons.c` | 画布、4-bit 抗锯齿字库、图标 |
| `wm/lyra-wm.c` | 窗口管理器：dock、标题栏、窗口管理、动画、事件循环；唯一动态链接 libX11 的二进制 |
| `wm/desk.c` | 桌面图标（主目录/桌面/文件系统/光盘 + `~/Desktop`），双击交给 lyra-fm |
| `wm/widgets.c` | 桌面小组件：`widgets[]` 表、开关面板、眼睛、拖动、配置读写 |
| `wm/wm.h` | 上面三个 .c 共享的画布原语、调色板、屏幕几何与回调 |
| `wm/lyra-fm.c` | 文件管理器；位置栏（主目录/桌面/根/仓库/光盘），接受 argv 路径 |
| `src/lyrapkg` | 组件目录的包管理器：`.lpkg`、Deb 远端、RPM 解包。Deb 的套件按目标根 glibc 选，`libc6` 永不安装 |
| `variants/*.mk` | 分支变量：内核、字体档、是否带 X11、ISO 名 |
| `tools/extract-modules.py` | 从 Arch 内核包提取模块清单 + 依赖闭包到 `vendor/<branch>/` |

## 5. 设计语言（别自作主张）

- 深色底是既定风格：桌面 `#080A12→#111626`，卡片 `#101524`，正文 `#E8EEFA`。
  2026-12-06 试过整套白底，被否决，已回退（`1e70fa3`）。不要再提议全局换肤。
- 强调色 `#589CF0`；成功 `#56C49A`；警告 `#DEAE60`；错误 `#E27068`。
- **`g_font_small`（11px）没有 CJK 字形。** 任何中文都必须用 `g_font_body`（14px），
  否则显示为空白。窗口标题就踩过这个坑。
- `draw_text(x, y)` 的 `y` 不是顶边，是基线附近；排版后必须截图核对，不要靠算。
- 圆角、间距、dock 尺寸都有常量，改之前先看同文件里相邻元素怎么摆。
- **桌面图标画在 base 里，不要做成窗口**：窗口会被 dock/其他窗口盖住逻辑反过来，
  还要处理焦点。画在壁纸上，X 的窗口栈天然把图标放在最下面。
- **不要用 xeyes 当桌面小组件**：它的窗口背景写死黑色，放在深色桌面上是补丁；
  眼睛是 WM 自己画的（`eyes_draw_at`），瞳孔用 `XQueryPointer` 跟指针。
- **小组件是 `wm/widgets.c` 里 `widgets[]` 的一行，画在壁纸上，不是窗口**。
  位置和开关存在 `/root/.config/lyra/widgets.conf`（`id on x y`）；加组件 =
  加一行 + `widget_draw()` 里一个分支，面板/拖动/持久化不用动。
- **桌面与小组件已经从 wm 本体拆出**（`wm/desk.c`、`wm/widgets.c`）。往
  `lyra-wm.c` 里加桌面逻辑之前先想清楚它属于哪一块；共享的东西放 `wm/wm.h`，
  不要把新的 `extern` 再塞回 wm.c 顶部。
- **`g_font_brand` 只有拉丁字形**。任何中文标题都得用 `g_font_head` 或
  `g_font_body`，否则整行空白——这个坑踩过两次（窗口标题、小组件面板标题）。
- **组件包的官方后缀是 `.lpkg`**：tar.gz 容器 + `usr/share/lyrapkg/<name>.manifest`
  （name/version/arch/entry/type）。安装器与 `lyrapkg` 都读 manifest；不要再往
  代码里加按包名写死的 entry 表。新仓库只发 `.lpkg`，但保留读旧 `.tar.gz` 的
  兼容分支。
- **`lyrapkg` 的输出必须是英文**：它跑在 xterm 里，xterm 只有 ASCII 字形，
  中文会变成乱码。图形安装器可以用中文。
- **自研 GUI 不是“X11 应用”**。X 只给窗口、事件和 `XPutImage` 的画布，像素由
  `fb.c` 画。写文档或提交信息时说“跑在 X 上的 surface”或“X 客户端”，不要
  暗示它们用 X 的绘图/字体。真正用 X 绘图的是 Xorg 和 xterm。
- **新窗口必须过 `xclient_announce()`**（`src/xclient.c`）：WM_CLASS、
  `_NET_WM_NAME`（UTF-8）、`_NET_WM_PID`、最小尺寸、`WM_DELETE_WINDOW`。
  少一样，窗口在别的 WM 或任务栏里就是无名氏。
- **XMapWindow 之后不能立刻 XSetInputFocus**：窗口还没 viewable，请求返回
  BadMatch（被 `on_xerror` 吞掉），标题栏是亮的但键盘没焦点。先 `XSync`。
  症状：新开的窗口收不到任何键，点一下鼠标才正常。

## 6. Secure Boot 的事实（别重新发明）

- 链：固件 db（Microsoft UEFI CA 2011）→ Ubuntu 的 shim（微软签）→ Canonical 的
  GRUB → Lyra 签的内核。前两环我们无法自己签；微软不给个人项目签 shim。
- 安装器写完 ESP 后，会写 `MokNew` 排队 + `MokTimeout = -1`，重启进 MokManager 菜单。
  一次确认后永久生效。
- **不要试图直接写 `MokList`**：efivarfs 创建变量时属性固定带 runtime 位，shim 会把
  带 RT 的 MokList 删掉，内核侧返回 `EINVAL`。这是实测结论，不是猜测。
- 2011 CA 已于 2026-06-27 停止签新 shim；长期要换 2023 CA 签的 shim 16.x。
  当前 `vendor/efi` 是 Ubuntu 15.8，属于老一代。

## 7. 发布流程

1. 改版本号：只改根目录 `VERSION`。`build.sh`、`boot.c`、`installer.c`、
   `variants/*.mk` 都从它读；发布前跑
   `grep -rn "Lyra 1\.[0-9]" --exclude-dir=docs .`，除历史文档外必须为空。
2. `VARIANT=... tools/build.sh` 三个分支全编。
3. 拷到 `dist/lyra-<ver>-{latest,stable,minimal}.iso`，重算 `dist/SHA256SUMS`，
   `sha256sum -c` 必须全过。
4. 提交用一句话说清"改了什么、为什么"，不要 `update`。
5. 推 GitHub：`main`；token 只放命令行环境变量，不写进 `.git/config`。
6. Release：tag `v<ver>`，正文用 `RELEASE-NOTES-<ver>.md`，资产是三个 ISO + SHA256SUMS。

## 7.5 功能完成的定义

**命令能跑通不算完成，用户不用终端能走完才算。**

反面例子：1.1 的组件系统能下载、校验、解包、写进 `/bin`，但装完没有入口，
用户还得开终端敲名字——整条价值链断在最后一步。1.2 的程序屋就是补这一步。

验收时问自己：一个不会用终端的人，从开机到用上这个功能，中间要不要打字？
要，就没做完。

## 8. GitHub 的现实

- WorkBuddy 的 GitHub **连接器只能操作已有仓库**（admin/push 有），
  `POST /user/repos` 会 403。建仓要么用户在网页建，要么给 classic PAT（`repo`）。
- 网络到 `github.com:443` 不稳，push 可能抽风；用
  `git -c http.version=HTTP/1.1 push` 重试几次，别改代码。
- 不要读用户的其他仓库，不要 clone、不要调 contents 接口。

## 9. 禁区清单

- ❌ 提交 `keys/lyra.key`、`vendor/`、`dist/`、`mobile/`、`build/`
- ❌ 未脱敏的聊天原文、token、内网地址写进仓库
- ❌ 全局 sed 式配色替换（白底事故的根源）
- ❌ 把 `libc6`/`libc-bin` 当普通 Deb 依赖装；Deb 依赖只看名字、不比对目标根 glibc
- ❌ 在 `init.c` 里写死驱动清单；模块走 `/lib/modules/<release>/` + busybox depmod/modprobe + modalias
- ❌ 自动探测 PCI 显示类设备（modalias 含 `bc03sc`）——探测失败会带走 simpledrm/fb0
- ❌ 在没截图/没跑通的情况下宣布"完成"
- ❌ 替用户决定版本号、仓库可见性、许可证
