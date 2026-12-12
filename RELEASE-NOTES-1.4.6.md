# Lyra 1.4.6

`lyrapkg` 能读外部的二进制仓库了。先说清楚做到哪、没做哪，免得又变成画饼。

## Deb：索引、依赖、解包都通了

```sh
lyrapkg deb update
lyrapkg deb deps hello
lyrapkg deb install hello
```

在 QEMU 里用本地镜像完整跑过一次 `hello`：

```
plan: gcc-12-base libgcc-s1 libc6 hello
fetching gcc-12-base 12.2.0-14+deb12u1
unpacking gcc-12-base
fetching libgcc-s1 12.2.0-14+deb12u1
unpacking libgcc-s1
fetching libc6 2.36-9+deb12u14
unpacking libc6 2.36-9+deb12u14
fetching hello 2.10-3
unpacking hello 2.10-3
installed: gcc-12-base libgcc-s1 libc6 hello
```

依赖是从 `Packages` 的 `Depends` 递归解出来的，按依赖在前、目标在后的顺序装。
版本约束（`libc6 (>= 2.34)`）忽略，只判断“在不在”。缺依赖时一次列全并退出 1：

```
lyrapkg: missing dependencies: libfoo libbar
```

镜像默认清华的 Debian bookworm：

```
LYRAPKG_DEB_URL=https://mirrors.tuna.tsinghua.edu.cn/debian
LYRAPKG_DEB_SUITE=bookworm
LYRAPKG_DEB_COMP=main
LYRAPKG_DEB_ARCH=amd64
```

三个实现细节：

- `.deb` 是 ar 归档，`ar p` 取出 `data.tar.*`，`tar xJf` 解到根
- 索引只下一次，存在 `/var/lib/lyrapkg/deb/Packages`
- 安装前做冲突检查：只拦**普通文件**，目录已存在不算冲突；不想拦就 `--force`

## RPM：解包能用，仓库索引没做

```sh
lyrapkg rpm install https://.../which-2.21-20.el8.x86_64.rpm
```

`rpm2cpio | cpio` 在 AlmaLinux 8 的包上验证过，文件能解出来。

**没有做 RPM 仓库的依赖解析**，原因不是懒：AlmaLinux 8 的 `primary.xml.gz` 是
78 MB，解压后接近 500 MB，在 6 MB 的系统上流式解析一遍要几分钟。把它叫“支持
RPM 远端”是骗人。等有了增量索引或 sqlite 索引再补。

## 修掉的四个 shell 坑

| 现象 | 原因 |
|---|---|
| `cmd_deb_update: not found` | 函数块插进了 `fetch()` 的 `case` 里 |
| 依赖计划里 `libc6` 出现两次 | POSIX shell 没有 `local`，递归把 `name` 覆盖了 |
| `would overwrite: /` | 冲突检查把 tar 的 `./` 当成根目录 |
| 目录也算冲突 | `tar t` 不区分文件与目录，改用 `tar tv` 跳过 `d` 开头 |

## 边界

- **不跑 maintainer 脚本**：`postinst`、`%post` 都不执行，systemd、ldconfig、
  用户创建这些副作用不会发生。
- **zstd 解不了**：Ubuntu 24.04 的 `data.tar.zst` 会明确报错，不是静默失败。
- **`--root` 遇到 usrmerge 会绕**：Debian 的 `/lib` 是指向 `usr/lib` 的链接，
  解到临时根时解析和真实根不同；装到 `/` 没这个问题。
- **ABI 不匹配**：Lyra 不是 Debian，装进来的 glibc 程序不一定能跑。这个工具
  解决“取包与解包”，不是“把 Debian 装进 Lyra”。

## 验证

- 宿主机复现 `ar p libc6.deb data.tar.xz | busybox tar xJf -`，`libc.so.6` 正确落盘
- QEMU Live：`deb update` 拉到 63440 个包；`deb info/deps/install` 全链路通过
- `rpm install` 用 AlmaLinux 8 的 `which-2.21-20.el8.x86_64.rpm` 解包成功
