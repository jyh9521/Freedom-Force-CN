# 《自由力量》简体中文汉化

《自由力量》（Freedom Force，2002）Steam 版的简体中文汉化，同时整合了 Steam 社区流传的鼠标修复，并修正宽屏比例。

> [!NOTE]
> 目前是 0.1.1 测试版，还没有发布下载。0.1.0 启动时找不到字库，这一版已经修正，还等待在游戏里确认。译文逐条对照英文翻译，还没有经人复核。已完成的检查和游戏内检查步骤见[验收记录](docs/ACCEPTANCE.md)。

## 安装

1. 从 Steam 安装游戏，启动一次英文版，确认能进主菜单，然后退出。
2. 运行 `FreedomForce-zh-CN-0.1.1.exe`，确认游戏目录。
3. 保持勾选“安装鼠标修复”，点“安装”。安装程序会从网上下载约 1.4 MB 的修复包并核对内容。
4. 照常从 Steam 启动。

下载不到修复包时，可以自己下载 [freedom_force_mouse_fix.zip](https://bold-sunset-b561.fgsfds-3dd.workers.dev/superheater/freedom_force_mouse_fix.zip)，放到安装程序旁边再点“安装”。不装鼠标修复时，汉化要等 Steam 版的 `fforce.exe` 解开自身保护后才能生效，这条路径更没有把握。

汉化对游戏目录的改动：

- 添加 `dinput.dll`（汉化插件）、`ffcn.ini`（插件设置）、`d3d8.dll`（d3d8to9，属于鼠标修复）、`ffcn-licenses.txt` 和一份安装记录。
- 添加 `Data\Lang\Chinese`，以及 `Data\Art\library` 里的中文字库和图片。原来的资源包不改动。
- 安装鼠标修复时替换 `fforce.exe`，原件改名为 `fforce.exe.original`。

卸载时再次运行安装程序，点“卸载”，`fforce.exe` 会还原。如果用 Steam 验证过文件，再运行安装程序点“修复”。

## 汉化范围

- 界面、起源、剧情和战斗字幕，共 7357 条
- 带文字的图片 35 张：界面标题、读取画面、起源动画的片名和说明框

语音保持英文。角色标志、漫画封面、拟声字、报纸和制作名单保留原图，其余见[已知问题](docs/KNOWN_ISSUES.md)。

## 整合的修复

来自 [Steam 讨论帖](https://steamcommunity.com/app/8880/discussions/0/358416640398103145/)：

| 问题 | 处理 |
|---|---|
| 鼠标移动不正常 | 换用修复包里的 `fforce.exe` 和 `d3d8.dll` |
| 宽屏下画面被拉伸 | 由汉化插件修正：上下视野不变，左右看到更多，文字保持原来的字形比例。不需要再装帖子里的宽屏补丁。把 `ffcn.ini` 里的 `Widescreen` 改成 0 可以关闭 |

帖子里的其他建议，遇到时可以试试：

- 没有声音时，在声音选项里把设备换成 DirectSound 或软件模拟。
- 无法启动时，给 `fforce.exe` 设置 Windows XP SP3 或 Windows 98 兼容模式。
- 改分辨率后重启一次游戏。
- 宽屏下鼠标横向移动比纵向快，这是游戏自己的特点。

## 做法

- 原版按单字节处理文本，只在空格处换行，字体也只有 224 个字符。插件在内存里让它接受 GB2312 双字节文本，并按中文规则换行。
- 插件改动前会逐处核对程序代码，有一处不符就什么都不改。
- 字体按原版的用途分开选，都是可以商用的开源字体：对白和界面用站酷快乐体配 Comic Relief，对应原版的漫画手写体；系统字体用 Fusion Pixel 像素字体；起源动画的片名用加粗倾斜的 Noto Sans SC。
- 图片全部由脚本重画，只从游戏里读取尺寸和文字的位置。渐变、描边、投影和倾斜照原图设置。

细节见[技术说明](TECHNICAL.md)。

## 从源码构建

需要 Windows、Python 3.12 以上、PowerShell 7、Visual Studio 2022 的 x86 C++ 工具。

```powershell
python -m pip install -r requirements.txt
python tools/fonts.py
python tools/check_terms.py --game <游戏目录>
python tools/build_font.py
python tools/build_text.py --game <游戏目录>
python tools/build_images.py --game <游戏目录>
pwsh -File tools/build_plugin.ps1
python -m unittest discover -s tests
python tests/test_engine.py --exe <修复包里的 fforce.exe> --game <游戏目录>
python tools/build_installer.py --version 0.1.1 --fix <freedom_force_mouse_fix.zip> --game <游戏目录>
```

游戏目录要是没有装过汉化的英文版。输入文件的来源和 SHA-256 见 [inputs.json](inputs.json)。安装程序生成在 `dist`。

译文在 [strings.json](locales/zh-CN/strings.json) 和 [captions.json](locales/zh-CN/captions.json)。译名见[名词表](locales/zh-CN/GLOSSARY.md)，写法见[翻译约定](locales/zh-CN/STYLE.md)。

## 许可

代码与文档采用 [MIT](LICENSE)，译文采用 [CC BY-SA 4.0](LICENSE-translations.md)。仓库不包含原版游戏文件和英文原文。第三方内容见[第三方说明](THIRD_PARTY.md)。
