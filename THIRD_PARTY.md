# 第三方说明

| 内容 | 来源与许可 | 用法 |
|---|---|---|
| ZCOOL KuaiLe（站酷快乐体） | ZCOOL，[SIL Open Font License 1.1](https://openfontlicense.org/) | 对白、界面文字，界面标题和说明框图片，安装程序的提示文字 |
| Comic Relief Bold | [The Comic Relief Project Authors](https://github.com/loudifier/Comic-Relief)，SIL Open Font License 1.1 | 对白和界面里的字母、数字 |
| Fusion Pixel 12px（缝合像素字体） | TakWolf，SIL Open Font License 1.1；含方舟像素字体、Cubic 11 和 Galmuri 的字形 | 系统字体 |
| Noto Sans SC | Google、Adobe，SIL Open Font License 1.1 | 片名、路牌和招牌图片 |
| Noto Serif SC | Google、Adobe，SIL Open Font License 1.1 | 报纸、证件和刻字图片 |
| ZCOOL QingKe HuangYou（站酷庆科黄油体） | ZCOOL，SIL Open Font License 1.1 | 拟声词和粗体招牌图片，安装程序的标题和按钮 |
| ZCOOL XiaoWei（站酷小薇体） | ZCOOL，SIL Open Font License 1.1 | 老式店招图片 |
| Ma Shan Zheng（马善政毛笔楷书） | Ma ShanZheng，SIL Open Font License 1.1 | 毛笔字图片 |
| Zhi Mang Xing（志莽行书） | Wei Zhimang，SIL Open Font License 1.1 | 涂鸦和签名图片 |
| Long Cang（龙藏体） | Chen Xiaomin，SIL Open Font License 1.1 | 手写便条图片 |
| Smiley Sans（得意黑） | atelierAnchor，SIL Open Font License 1.1 | 标题徽标和倾斜的招牌图片 |
| Font Awesome Free 6.7.2 | Fonticons, Inc.，图标采用 [CC BY 4.0](https://fontawesome.com/license/free) | 安装程序里的博客和哔哩哔哩图标。图形没有改动，只换了颜色和大小 |
| d3d8to9 | Patrick Mours，[BSD 2-Clause](https://github.com/crosire/d3d8to9/blob/main/LICENSE.md) | 安装程序里的 `d3d8.dll`，取自鼠标修复包，没有改动 |
| 鼠标修复 | [Steam 讨论帖](https://steamcommunity.com/app/8880/discussions/0/358416640398103145/)里的 `freedom_force_mouse_fix.zip` | 只取其中的 `d3d8.dll`。`fforce.exe` 是游戏程序，不放进仓库和安装程序；它修正的问题由插件在内存里处理，代码另写 |
| SUWSF | PhantomGamers，[MIT](https://github.com/PhantomGamers/SUWSF) | 帖子里的宽屏修复用它改写比例常数。我参考了这些位置，代码另写，不包含它的文件 |
| Freedom Force | Irrational Games 及其权利人 | 需要自行拥有游戏 |

字体由 `tools/fonts.py` 从 Google Fonts 以及 Fusion Pixel、Smiley Sans 的发布页下载并核对，仓库不带字体文件。这些字体都允许商用。各许可的全文随安装程序放进游戏目录的 `ffcn-licenses.txt`。

游戏内容仍归各自的权利人所有，不在本工程的许可范围内。
