# Lweios

> 名义上是 weios，心里是 Linux。

Lweios 保留了 weios 的启动画面、抗锯齿字体和终端手感，但**内核换成了现成的 Linux 7.2.14**——
Arch 官方仓库里编译好的 `bzImage`，没有自己编译一行内核代码。

## 为什么换心

weios 是自己写的 744 KB 裸机内核：Multiboot2、e1000、TCP/IP、TLS 1.3、浏览器，全部从零。
它能打开 `https://example.com/`，但每加一个驱动都要重写一遍。

Lweios 反过来：内核、驱动、网络栈、文件系统、调度器全部交给 Linux，
我们只保留"脸"——启动画面、字体、窗口感、终端。这就是"名义上还是 weios"的意思。

## 里面是什么

| 层 | 来源 |
|---|---|
| 内核 | Arch Linux `linux` 7.2.14-arch1-1，编译于 2026-10-30，原样使用 |
| initramfs | 本项目构建：busybox 1.36.1（静态）+ 自写 init |
| 图形 | 自写：直接写 `/dev/fb0`，复用 weios 的 4-bit 抗锯齿字库、图标蒙版与绘制代码 |
| 终端 | 自写：`forkpty` + 终端模拟器，处理基础 ANSI 序列 |
| 网络 | Arch 原版 `e1000.ko` + busybox `ip`，静态地址 10.0.2.15 |

自写代码约 1200 行（不含 3.2 MB 自动生成的抗锯齿字库和图标蒙版）。

## 构建

```bash
cd lweios
make iso              # 编译 init、打包 initramfs、生成 GRUB ISO
bash tools/run.sh     # 启动 QEMU（有窗口）
bash tools/shot.sh /tmp/x.ppm 24   # 无窗口截图，24 秒后抓屏
```

等价的手动启动：

```bash
qemu-system-x86_64 -cdrom lweios.iso -m 512 -vga std \
  -netdev user,id=n0 -device e1000,netdev=n0
```

启动后**按任意键**进入终端。`uname -a` 会告诉你真正的心是谁。

## 实测结果

```
lweios:/# uname -a
Linux archlinux 7.2.14-arch1-1 #1 SMP PREEMPT_DYNAMIC Fri, 30 Oct 2026 14:32:40 +0000 x86_64 GNU/Linux

lweios:/# ping -c 2 10.0.2.2
2 packets transmitted, 2 packets received, 0% packet loss

lweios:/# nslookup example.com
Name:    example.com
Address: 104.20.23.154
Address: 172.66.147.243
```

`shots/` 下有对应截图。

## 和 weios 的分工

| | weios | Lweios |
|---|---|---|
| 内核 | 自写，744 KB | Linux 7.2.14，17 MB |
| 驱动 | e1000 / PS-2 / VBE，手写 | 内核自带，模块化 |
| 网络 | 自写 TCP/IP + TLS 1.3 | Linux 网络栈 |
| 浏览器 | 自写渲染器，支持 HTTPS | 不提供（用终端） |
| 启动 | 约 1 秒 | 约 2 秒（内核 1.8 s） |
| 扩展性 | 每加一个设备要写驱动 | 加载模块即可 |

两者共用同一套字体与绘制代码，所以看起来是同一个系统。

## 一个踩过的坑

`simpledrm`（内核的通用显示驱动）给用户态的是一个**影子缓冲**：
`mmap(/dev/fb0)` 之后直接写像素，数据只会停在内存里，扫描输出永远是黑的。
必须再发一次 `FBIOPAN_DISPLAY`，让 fbdev 的 damage helper 把影子 blit 到真实显存。
`src/fb.c` 的 `fb_flush()` 最后一行就是这件事。

另外 `CONFIG_STRICT_DEVMEM` 会拒绝 `mmap(/dev/mem, 0xfd000000)`，
所以"直接映射显存"这条捷径在 Arch 内核上走不通。

## 已知限制

- initramfs 全在内存里，重启即还原，没有持久化存储
- 网络是固定 IP（QEMU user net），没有跑 DHCP 客户端
- 只支持 32bpp framebuffer（当前 simpledrm 的输出格式）
- 终端只处理 ASCII 和少量 ANSI 序列，中文不显示
- 需要 x86_64 CPU 和 512 MB 内存
- 用的是 Arch 通用内核，追求"最新"而不是"最小"

## 目录

```
lweios/
├── src/            init（PID 1）、终端、fb、字体
├── boot/grub/      grub.cfg
├── vendor/         Arch 内核、busybox、e1000.ko（预编译，原样使用）
├── tools/          build.sh / run.sh
├── shots/    实测截图
└── lweios.iso      可启动镜像
```
