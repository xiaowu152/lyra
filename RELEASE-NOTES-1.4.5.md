# Lyra 1.4.5

组件系统不再是“画饼”。定下了官方后缀 `.lpkg`，包里有 manifest，仓库有了一个
真正的公网地址。

## 官方格式：`.lpkg`

一个 tar.gz 容器，根是 `/`，多一份清单：

```
usr/share/lyrapkg/nano.manifest
  name=nano
  version=8.2
  arch=x86_64
  entry=/bin/nano
  type=tui
```

`entry` / `type` 以前写死在 `lyrapkg` 和安装器的 `case` 里，现在跟着包走。
加一个组件不用改代码，只要打包时写对 manifest。

兼容：1.4.4 及更早发的 `.tar.gz` 仍然能装；新仓库只发 `.lpkg`。

## 仓库真的在网上了

`repo/` 的静态副本挂在 GitHub Pages：

```
https://xiaowu152.github.io/lyra/repo/
```

`/etc/lyrapkg.conf` 的默认 `LYRAPKG_URL` 指向它。`lyrapkg update` 拉索引，
`install` 下 `.lpkg`；光盘和硬盘上的 `/repo`、`/media/repo` 仍然是离线后备，
顺序没变，所以没网时照样能装。

## 终端输出改成英文

`lyrapkg` 跑在 xterm 里，xterm 只有 ASCII 字形——之前“获取 / 校验 / 解包”
在终端里全是 `è·å`。现在：

```
# lyrapkg install lua
fetching lua 5.4.7 (174 KB)
local copy
verifying
unpacking
installed lua
```

图形安装器仍然是中文，它有完整中文字库。

## 安装器也读 manifest

写盘时装组件的那一段，原来用一张 `case` 表把包名映射到 `entry`，现在先读目标盘上
的 `usr/share/lyrapkg/<name>.manifest`，没有才回退旧表。所以“目录里选中的组件”
装到硬盘后，程序屋里的入口和 manifest 一致。

## 验证

- `tools/build-components.sh` 重新定义 pack：`.lpkg` + manifest，索引里的
  size/sha256 同步
- Live 里 `lyrapkg install lua`：`fetching → local copy → verifying →
  unpacking → installed`，`/usr/bin/lua` 存在
- `lyrapkg install nano` 后 `/usr/share/lyrapkg/nano.manifest` 内容正确
- `lyrapkg remove` 按 files 列表删干净
- Pages 上 `repo/index`、`repo/pkgs/*.lpkg` 可访问（HTTP 200）
