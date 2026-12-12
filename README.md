# BetterWinLockScreen

项目许可证：[![License: LGPL-2.1](https://img.shields.io/badge/License-LGPL--2.1-blue.svg)](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html)

[![Platform: Windows](https://img.shields.io/badge/platform-Windows-0078D4.svg)](https://www.microsoft.com/windows)
[![C++](https://img.shields.io/badge/C%2B%2B-00599C?logo=cplusplus&logoColor=white)](https://isocpp.org/)
[![WebView2](https://img.shields.io/badge/UI-WebView2-0078D4.svg)](https://developer.microsoft.com/microsoft-edge/webview2/)
[![FFmpeg](https://img.shields.io/badge/media-FFmpeg-007808.svg)](https://ffmpeg.org/)
[![Last Commit](https://img.shields.io/github/last-commit/TengYve-Technology/BetterWinLockScreen?color=blue)](https://github.com/TengYve-Technology/BetterWinLockScreen/commits)

BetterWinLockScreen 是一个适用于 Windows 的自定义锁屏程序。它使用 WebView2 显示锁屏和设置界面，可设置背景图片或视频、锁屏密码、时间显示及界面文字。

> 本项目提供的是应用内锁屏，不是 Windows 系统登录界面的替代品。请勿将其作为保护敏感数据或替代 Windows 账户安全措施的唯一手段。

## 功能

- 自定义锁屏背景图片；也可播放视频、GIF、APNG 和动态 WebP。
- 设置应用内解锁密码、欢迎文字、用户名标签、时间格式和字体。
- 提供中文和英文界面，以及背景图片裁切选项。
- 使用本地 WebView2 页面显示锁屏与配置界面。

## 使用方法

1. 从本仓库获取项目文件，并保持发布包中的文件和目录结构不变。
2. 运行 `config_tool.exe`，选择背景并设置所需选项，然后保存。
3. 运行 `lock.exe` 启动锁屏。

运行程序需要[安装 Microsoft Edge WebView2 Evergreen Runtime](https://developer.microsoft.com/zh-cn/microsoft-edge/webview2/?form=MA13LH&cs=3397636917#download)。若要播放视频或动图，请确保 `ffmpeg.exe` 位于程序目录，或将 `ffmpeg` 的完整 zip 直接解压到自带的 `ffmpeg-2026-12-03-git-979c397ce7-full_build` 目录中，类似于 `ffmpeg-2026-12-03-git-979c397ce7-full_build\bin\ffmpeg.exe`，详细说明见该目录下的 `README.txt`。

## 从源码编译

本项目目前仅支持 Windows。提供的 `build.bat` 使用 MinGW-w64 的 `g++` 编译，编译器需支持 C++17。请先安装 MinGW-w64，并确保 `g++` 可从命令行调用，然后在项目目录运行：

```bat
build.bat
```

脚本会生成 `lock.exe` 和 `config_tool.exe`。编译需要 WebView2 头文件；运行需要 `WebView2Loader.dll` 和 Microsoft Edge WebView2 Evergreen Runtime。

手动编译同样需要在 Windows 环境下使用支持 C++17 的 MinGW-w64 `g++`。其他编译器尚未验证。

以 `g++` 为例，编译 `lock.exe` 的指令为 `g++ -o lock.exe lock.cpp -mwindows -DUNICODE -D_UNICODE -IWebView2\include -lcredui -lcomctl32 -ladvapi32 -lcrypt32 -lgdi32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -O2 -std=c++17`。

## Linux 用户

本项目不支持 Linux。Linux 用户可参考 [betterlockscreen](https://github.com/betterlockscreen/betterlockscreen)。

## 依赖

- **Material Web：** [material-components/material-web](https://github.com/material-components/material-web)，用于配置界面的 Material Design 组件。随附版本为 2.5.0，采用 Apache-2.0 许可证；其 Lit 依赖及 tslib 的许可证信息见 [`THIRD_PARTY_NOTICES.txt`](THIRD_PARTY_NOTICES.txt) 和 `vendor/licenses/`。
- **Microsoft WebView2：** 本项目使用 WebView2 SDK 接口和 Microsoft 提供的 `WebView2Loader.dll`。相关许可与声明见 `WebView2/LICENSE.txt` 和 `WebView2/NOTICE.txt`。
- **FFmpeg：** 随附的 Windows 构建由 [gyan.dev](https://www.gyan.dev/ffmpeg/builds/) 提供，用于播放视频和动图；对应 FFmpeg 源码版本为 [979c397](https://github.com/FFmpeg/FFmpeg/commit/979c397ce7)。该构建采用 GPLv3，重新分发时请遵守其条款，并保留随附的许可证、说明及对应源码。
- **思源黑体（Source Han Sans SC）：** 字体由 Adobe 提供，采用 SIL Open Font License 1.1；许可文本见 `assets/fonts/OFL.txt`。
- **Google Sans：** 项目文件中包含该字体，但当前文件未附带许可证。重新分发包含此字体的版本前，请先确认相关授权。

感谢以上项目、工具和资源的作者及维护者喵呜！！更多第三方版权和许可信息请参阅 [`THIRD_PARTY_NOTICES.txt`](THIRD_PARTY_NOTICES.txt) 及各组件目录中的许可文件。

## 贡献者

---

![](https://github.com/TengYve-Technology/BetterWinLockScreen/graphs/contributors)
