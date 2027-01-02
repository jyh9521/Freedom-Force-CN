# 《自由力量》简体中文汉化

《自由力量》（Freedom Force，2002）Steam 版和 GOG 版的简体中文汉化，同时整合了 Steam 社区流传的鼠标修复，并修正宽屏比例。

> [!NOTE]
> [Releases](https://github.com/jyh9521/Freedom-Force-CN/releases) 里是 0.1.21 测试版，只支持 Steam 版；GOG 版从 0.1.22 起支持。0.1.20 用脚本辅助跑过全部任务和片尾，发现的显示问题已在 0.1.21 里改正。译文逐条对照英文翻译，已逐条审阅，并已实际通关。已完成的检查和游戏内检查步骤见[验收记录](docs/ACCEPTANCE.md)。

## 安装

1. 安装 Steam 版或 GOG 版游戏，启动一次英文版，确认能进主菜单，然后退出。
2. 下载并运行 `FreedomForce-zh-CN-v0.1.21.exe`，确认游戏目录，点“安装”。装过旧版的点“更新”。两个版本都装了时默认选 Steam 版，要装到 GOG 版就点“更改”。
3. 照常启动游戏。

安装程序是单个文件，不用另外装运行库，也不用联网。鼠标修复已经包含在汉化里。

汉化对游戏目录的改动：

- 添加 `dinput.dll`（汉化插件）、`ffcn.ini`（插件设置）、`d3d8.dll`（d3d8to9）、`ffcn-licenses.txt` 和一份安装记录。
- 添加 `Data\Lang\Chinese`，以及 `Data\Art` 里的中文字库和图片。
- 原来的资源包和 `fforce.exe` 不改动。0.1.1 及更早的版本换过 `fforce.exe`，更新时不动它，卸载时还原。

卸载时再次运行安装程序，点“卸载”。如果用 Steam 或 GOG Galaxy 验证过文件，再运行安装程序点“修复”。

## 汉化范围

- 界面、起源、剧情和战斗字幕，共 7357 条
- 过场影片的字幕：12 段影片，280 条
- 带文字的图片 395 张：界面标题、拟声词、影片里的片名和旁注、漫画封面、标题徽标、关卡里的招牌和广告、制作人员表

语音保持英文。制作人员表里的人名、公司名和缩小后看不清的小字保留原文，其余见[已知问题](docs/KNOWN_ISSUES.md)。

## 整合的修复

来自 [Steam 讨论帖](https://steamcommunity.com/app/8880/discussions/0/358416640398103145/)：

| 问题 | 处理 |
|---|---|
| 鼠标移动不正常，镜头自己转动 | 由汉化插件在内存里修正，不替换 `fforce.exe`；修复包里的 `d3d8.dll` 一并装上。指针速度与 Windows 桌面一致，可以用 `ffcn.ini` 里的 `Speed` 调快或调慢 |
| 宽屏下画面被拉伸 | 由汉化插件修正：上下视野不变，左右看到更多，文字保持原来的字形比例。不需要再装帖子里的宽屏补丁。把 `ffcn.ini` 里的 `Widescreen` 改成 0 可以关闭 |

另外，镜头能拉得比原版更远，默认开启。`ffcn.ini` 里的 `MaxZoom` 可以调整距离，改成 0 恢复原版。

帖子里的其他建议，遇到时可以试试：

- 没有声音时，在声音选项里把设备换成 DirectSound 或软件模拟。
- 无法启动时，给 `fforce.exe` 设置 Windows XP SP3 或 Windows 98 兼容模式。
- 改分辨率后重启一次游戏。

## 做法

- 原版按单字节处理文本，只在空格处换行，字体也只有 224 个字符。插件在内存里让它接受 GB2312 双字节文本，并按中文规则换行。
- 插件改动前会逐处核对程序代码，有一处不符就什么都不改。
- 字体按原版的用途分开选，都是可以商用的开源字体：对白和界面用站酷快乐体配 Comic Relief，对应原版的漫画手写体；系统字体用 Fusion Pixel 像素字体；起源动画的片名用加粗倾斜的 Noto Sans SC。
- 图片由脚本改画：先抹掉原来的字，按周围的色块、线条和渐变补全字下面的画面，再按原图的颜色、描边、投影、倾斜和排列写上中文。每张图的画法记在 [images.json](locales/zh-CN/images.json)，画面从玩家自己的游戏里读取，仓库和安装程序都不带原图。主菜单的标题徽标是重新绘制的高清版，见 [logo.png](assets/logo.png)。
- 图片按原来的字形选字体，招牌、报纸、喷漆、手写便条和拟声词各用不同的字体。

细节见[技术说明](TECHNICAL.md)。

## 从源码构建

需要 Windows、Python 3.12 以上、PowerShell 7、Visual Studio 2022 的 x86 C++ 工具。

```powershell
python -m pip install -r requirements.txt
python tools/fonts.py
python tools/check_terms.py --game <游戏目录>
python tools/build_font.py
python tools/build_text.py --game <游戏目录>
python tools/build_subtitles.py --game <游戏目录>
python tools/build_images.py --game <游戏目录>
python tools/redraw.py --game <游戏目录>
python tools/check_shown.py --game <游戏目录>
pwsh -File tools/build_plugin.ps1
python -m unittest discover -s tests
python tests/test_engine.py --exe <GOG 版的 fforce.exe> --game <游戏目录>
python tools/build_installer.py --version 0.1.22 --fix <freedom_force_mouse_fix.zip> --game <游戏目录> --gog <GOG 版目录>
```

游戏目录要是没有装过汉化的英文版。输入文件的来源和 SHA-256 见 [inputs.json](inputs.json)。`test_engine.py` 也可以用修复包里的 `fforce.exe`，两者相同。`--gog` 可以省略，写上时会用 GOG 版再测一遍安装。不写 `--fix` 时取用游戏目录里的 `d3d8.dll`，并核对 SHA-256。安装程序生成在 `dist`。

译文在 [strings.json](locales/zh-CN/strings.json) 和 [captions.json](locales/zh-CN/captions.json)，影片字幕的时间在 [subtitles.json](locales/zh-CN/subtitles.json)。译名见[名词表](locales/zh-CN/GLOSSARY.md)，写法见[翻译约定](locales/zh-CN/STYLE.md)。

## 许可

代码与文档采用 [MIT](LICENSE)，译文采用 [CC BY-SA 4.0](LICENSE-translations.md)。仓库不包含原版游戏文件和英文原文。第三方内容见[第三方说明](THIRD_PARTY.md)。
