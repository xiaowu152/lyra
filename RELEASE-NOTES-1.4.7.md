# Lyra 1.4.7

1.4.6 的 Deb 安装会把 `libc6` 当成普通依赖装进去。这不是小毛病：plan 里出现
`libc6 2.36-9+deb12u14`，装到一台 glibc 2.39 的机器上，就是拿 Debian 的 loader
覆盖现有的 loader；反过来，在 glibc 2.31 的机器上装 bookworm 的包，二进制一执行
就是 `version 'GLIBC_2.36' not found`。这一版把 glibc 当成硬门槛，不是建议。

## 先看目标根有什么 glibc

`lyrapkg` 直接读目标根里的 `lib/x86_64-linux-gnu/libc.so.6`（`lib64`、`lib`、
`usr/lib/...` 也认），从它自己的版本横幅里取号，不执行外来 loader。`--root`
指到哪个根，就按哪个根判断；空目录（只做暂存）才退回当前系统。

## 套件跟着 glibc 走

没有 `LYRAPKG_DEB_SUITE` 时，按机器的 glibc 选 Debian 套件，不再写死 bookworm：

| glibc | 套件 |
| --- | --- |
| ≥ 2.41 | trixie |
| ≥ 2.36 | bookworm |
| ≥ 2.31 | bullseye |
| ≥ 2.28 | buster |

```
glibc 2.31 -> debian bullseye
fetching .../dists/bullseye/main/binary-amd64/Packages.gz
index: 58657 packages
```

索引旁边记一个 `suite` 文件。换了一台 glibc 更老的根来装，旧索引不会被悄悄复用，
会按新套件重抓。手工指定套件仍然可以，但下面的门槛照样要过。

## libc6 永不安装

`libc6`、`libc-bin`、`libc6-dev`、`libc-dev-bin`、`linux-libc-dev` 属于地基：
`deb_visit` 不再递归它们的依赖，安装循环不会下载它们，`deb remove libc6` 直接
拒绝。1.4.6 那个 plan 现在是：

```
plan: gcc-12-base libgcc-s1 hello
```

## 整份计划先过门槛，一个文件都不先解

之前是边下边装，装到第三个包发现 glibc 不够，前两个已经躺在盘上了。现在先算完
依赖，逐条比对 `Depends` 里的 `libc6 (>= X)`，全部合格才开第一个包：

```
plan: needs36
glibc 2.31, suite bullseye
lyrapkg: glibc 2.31 is too old for: needs36(>=2.36) - nothing was installed
```

`--force` 只跳过"会不会覆盖文件"的检查，不跳过 glibc。`deb deps` 也会先把
`incompatible:` 列出来再退出 1；`deb info` 多一行
`glibc: this system 2.39, package needs 2.34`。

下载缓存按索引里的 SHA256 校验。上一次中断留下的 `.deb` 如果来自另一个套件，
校验不过就丢掉重下，不会被当成这次的包解开——这个坑是测试时真的踩到的：
bullseye 的 `hello 2.10-2` 躺在那儿，bookworm 的计划照样打印 `hello 2.10-3`。

## 实测

目标根放一份 2.31 的 libc 横幅，用清华 bullseye 索引：

```
plan: hello
glibc 2.31, suite bullseye
fetching hello 2.10-2
unpacking hello_2.10-2_amd64
installed: hello
$ /tmp/t231/usr/bin/hello
Hello, world!
```

同一个根上换一个 `Depends: libc6 (>= 2.36)` 的包，被上面那段错误挡下，`/tmp/t231`
里没有多出任何文件。宿主根是 2.39，`hello` 的依赖解析结果是
`gcc-12-base libgcc-s1 hello`，`libc6` 不再出现。

## 还没做

- 只强制 `libc6` 的下限。其它版本约束（`libssl3 (>= 3.0.0)` 之类）仍然只看
  "在不在"，ABI 对不对不管。
- `Pre-Depends` 还没读，只读 `Depends`。
- RPM 仍然没有依赖数据，只解包，不检查 glibc。
- 目标根里连 glibc 都没有时，Deb 安装直接拒绝——没有 loader，装了也跑不起来。
