# 第三方说明

| 内容 | 来源与许可 | 用法 |
|---|---|---|
| LXGW Marker Gothic（霞鹜漫黑） | LXGW，[SIL Open Font License 1.1](https://openfontlicense.org/) | 游戏内的文字和重画的图片 |
| d3d8to9 | Patrick Mours，[BSD 2-Clause](https://github.com/crosire/d3d8to9/blob/main/LICENSE.md) | 安装程序里的 `d3d8.dll`，取自鼠标修复包，没有改动 |
| 鼠标修复 | [Steam 讨论帖](https://steamcommunity.com/app/8880/discussions/0/358416640398103145/)里的 `freedom_force_mouse_fix.zip` | 其中的 `fforce.exe` 是游戏程序，不放进仓库和安装程序，安装时从原地址下载 |
| SUWSF | PhantomGamers，[MIT](https://github.com/PhantomGamers/SUWSF) | 帖子里的宽屏修复用它改写比例常数。我参考了这些位置，代码另写，不包含它的文件 |
| Freedom Force | Irrational Games 及其权利人 | 需要自行拥有游戏 |

字体由 `tools/fonts.py` 从 Google Fonts 下载并核对，仓库不带字体文件。各许可的全文随安装程序放进游戏目录的 `ffcn-licenses.txt`。

游戏内容仍归各自的权利人所有，不在本工程的许可范围内。
