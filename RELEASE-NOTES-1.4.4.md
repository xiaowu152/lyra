# Lyra 1.4.4

把“X11 应用”这个说法改准，并让自研窗口在 X 协议上站得住。

## X 只给框，像素是 Lyra 画的

这话之前写在代码注释里，README 却把它们统称“X11 桌面”。现在打开说：

| 程序 | 窗口里的像素谁画 | X 做什么 |
|---|---|---|
| Xorg | X 协议与显卡驱动 | 全部 |
| xterm | X 核心字体、X 绘图 | 全部 |
| lyra-wm / fm / store / install / term | `fb.c` / `font.c` / `icons.c` | 窗口、事件、焦点、SHAPE、`XPutImage` |

自研的五個 GUI 是**像素 surface 客户端**，不是 X 绘图客户端。`lyra-wm.c` 里
`XPutImage` 出现 4 次，`lyra-fm.c` 和 `src/xui.c` 各 1 次；绘制原语只有 dock
按钮用到 `XFillRectangle`。真正用 X 画东西的只有 Xorg 和 xterm。

为什么保留自绘：4-bit 抗锯齿字库、中文、圆角、统一视觉，X 核心字体都没有；
Xft 会把 freetype/fontconfig 变成每个客户端的硬依赖，字形也会和登录页、
安装器、framebuffer 桌面分叉。代价也写明：没有字体缓存、没有硬件合成、
每帧一次 `XPutImage`。

README 新增「别再叫它“X11 应用”」一节，`AGENTS.md` 加了同样的约束。

## 窗口现在会自报家门

新增 `src/xclient.c` 的 `xclient_announce()`，五个 X 客户端统一调用：

```
WM_CLASS(STRING) = "lyra-fm", "LyraFm"
_NET_WM_NAME(UTF8_STRING) = "文件管理器"
_NET_WM_PID(CARDINAL) = 21168
WM_NORMAL_HINTS: minimum size 560 by 360
WM_PROTOCOLS: WM_DELETE_WINDOW
```

之前只有 `XStoreName`（Latin-1，中文标题在别的 WM 里会乱）和一个 DELETE 协议。
现在 `WM_CLASS` 让任务栏和别的窗口管理器能认人，`_NET_WM_NAME` 保证中文标题
正确，`_NET_WM_PID` 让 `xkill`/排障能找到进程，最小尺寸防止窗口被缩成一条线。

## 验证

- Xvfb + `xprop`：`lyra-fm`、`lyra-store` 的属性逐项核对
- 三个分支重编，桌面/文件管理器/组件目录截图无变化
- QEMU 冒烟：Live 进桌面、dock 打开文件管理器
