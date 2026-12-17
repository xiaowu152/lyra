# Lyra 1.4.8

1.4.7 的 ISO 里只有 26 个模块，真机上最常见的 NVMe、新网卡、USB 键盘之外的输入设备、
虚拟机显卡都没覆盖。这一版把模块集扩到 194 / 196 个，并且换了加载方式：不再在
`init.c` 里写死清单，而是按设备的 modalias 交给 busybox modprobe。

内核同时跟进到 Arch 当前版本：`latest` 7.3.7-arch1-1，`stable` 6.18.67-1-lts。

## 模块怎么装、怎么选

`tools/extract-modules.py` 的清单扩成六大类，依赖闭包自动补齐：

| 类别 | 例子 |
|---|---|
| 存储 | NVMe、ATA/IDE（PIIX/VIA/SiS/AMD/JMicron/Marvell）、`sr_mod`、USB 存储/`uas`、SD 卡（`sdhci*`/`rtsx*`）、VMD、`megaraid_sas`/`mpt3sas`/`aacraid`/`hpsa`/`smartpqi` |
| 文件系统 | xfs、f2fs、vfat、exfat、ntfs3、udf、squashfs、overlay、UTF-8/GBK NLS（ext4 和 btrfs 内建） |
| 有线网卡 | Intel e1000/e1000e/igb/igc/ixgbe/i40e/iavf/ice、Realtek r8169/8139/rtase、Broadcom tg3/bnx2/bnx2x/bnxt_en、Atheros/Marvell/VIA/SiS、USB 网卡 r8152/ax88179/asix/cdc_*、VM 的 virtio-net/vmxnet3/hv_netvsc/ena/gve |
| 显示 | i915、xe、amdgpu、radeon、nouveau、ast、mgag200、vmwgfx、vboxvideo、qxl、bochs、cirrus-qemu、virtio-gpu、hyperv_drm |
| 输入 | psmouse、i2c-hid、hid-multitouch、Logitech/Microsoft/Apple/Elan HID |
| 虚拟机 | virtio_input/balloon、vboxguest/vboxsf、vmw_pvscsi/vmw_vmci、hv_storvsc/hv_utils |

构建时 `busybox depmod -b rootfs <release>` 生成 `modules.dep` 和 `modules.alias`，
放进 `/lib/modules/<release>/`；`/sbin/modprobe` 指向 busybox。启动时 `init`：

1. 先无条件 `modprobe` 一小撮基础模块：nvme、ata_piix、ata_generic、usb-storage、uas、
   sr_mod、cdrom、isofs——晚一秒才枚举出来的 U 盘也能直接挂上；
2. 扫 `/sys/bus/*/devices/*/modalias`，每个别名调一次 `modprobe -q <alias>`，
   由 `modules.alias` 找到驱动、由 `modules.dep` 补齐依赖；
3. 只有匹配到硬件的模块才会加载：QEMU 里不会把 amdgpu 拉进内存；
4. 文件系统模块（vfat、xfs……）不用扫，内核在 mount 时会自己调 `/sbin/modprobe`。

工程上的效果是 `init.c` 里不再有模块名清单，换内核只要重跑提取脚本。

## 显示：故意不把 PCI 显卡交给 DRM

这一版踩到一个必须写下来的坑。`-vga vmware` 下 `vmwgfx` 会先摘掉 simpledrm 的
framebuffer，然后探测失败（QEMU 模拟的 SVGA2 没有 pitchlock，`probe ... error -38`），
结果 `/dev/fb0` 直接消失，`init` 掉进控制台 shell：

```
lyra[  7.19]: vmwgfx ... Hardware has no pitchlock
lyra[  7.19]: vmwgfx ... probe with driver vmwgfx failed with error -38
lyra[  7.39]: fb_init failed, falling back to console shell
```

没有固件的 amdgpu 真卡上也会是同一结果。所以 `mods_probe()` 对 PCI 显示类设备
（modalias 里的 `bc03sc`）选择跳过：让 simpledrm/efifb 的 framebuffer 留在原地，
X 的 modesetting 驱动在 simpledrm 上一样能用。virtio-gpu 走 virtio 总线，不受这条
规则影响，会正常加载并把分辨率提到 1280×800。

驱动文件仍然随盘携带，需要时可以在终端里手动 `modprobe i915` 之类——但默认不赌。

## 实测

QEMU，512 MB 内存，BIOS 启动：

| 显示 | 结果 |
|---|---|
| `-vga std` | `mods: 29 device aliases probed` → `1024×768 · simpledrm` → X up |
| `-vga vmware` | 同上，simpledrm，X up（修复前掉进 shell） |
| `-vga virtio` | `1280×800 · virtio_gpu` → X up |
| stable（6.18.67-1-lts） | `mods: 29` → `1024×768 · simpledrm` → DHCP → X up |
| minimal | 无模块目录，`mods_probe` 直接返回，`1024×768 · simpledrm`，不受影响 |

## 体积的代价

| | 1.4.7 | 1.4.8 |
|---|---|---|
| 模块数（latest / stable） | 26 / 26 | 194 / 196 |
| 模块解压后 | 4.7 MB | 115 MB / 109 MB |
| initramfs（gzip） | 31.3 MB | 57.8 MB / 56.5 MB |
| ISO | 60 MB / 59 MB | 86.5 MB / 84.3 MB |

开机多花约 2 秒（initrd 变大 + 1.7 秒的 modalias 探测），512 MB 内存仍能跑。

## 没做的

- 无线网卡没带：需要固件、`wpa_supplicant`，Lyra 两样都没有。
- 声卡、摄像头、蓝牙、打印机的驱动没进清单（系统里也没有对应的用户态）。
- 没有 udev：开机后插上的设备不会被识别，要重启；开机前插好的 U 盘会由基础模块接住。
- 没有 GPU 固件（`linux-firmware`），所以 i915/amdgpu 之类默认不加载。
- Modalias 之外没有自动加载其它模块；需要者手动 `modprobe`。
