# AppleMusicTrayLite

**Minimalist Windows 11 tray companion for Microsoft Store Apple Music.**

**Windows 11 商店版 Apple Music 极简托盘伴侣。**

[简体中文](#简体中文) · [English](#english)

---

## 简体中文

### 核心特性

#### 最小化到系统托盘
最小化后隐藏至系统托盘继续后台播放，单击托盘图标即可恢复。

#### 消除迷你窗任务栏占位
打开迷你播放程序时自动隐藏主窗并移除其任务栏占位，关闭或最小化后按来源自然返回。

### 运行要求

* Windows 11 22H2+（x64）
* Microsoft Store 版 Apple Music

### 使用

1. 从 Releases 下载 `AppleMusicTrayLite.exe` 并运行。
2. 最小化 Apple Music 后，右键托盘图标可管理自启或退出。

> 首次运行如遇 Windows SmartScreen 提示，点 **「更多信息」→「仍要运行」** 即可。

### 诊断日志

默认不写入日志。排查问题时先右键托盘选择 **「退出工具」**，再运行：

```bat
.\AppleMusicTrayLite.exe /debug
```

复现后将 `%TEMP%\AppleMusicTrayLite.log` 附在 Issue 中即可。

### 编译

**Windows**（Visual Studio x64 C++）

```bat
.\build.cmd
```

**Linux**（`mingw-w64`）

```bash
sudo apt install mingw-w64
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-gcc -O2 -municode -mwindows AppleMusicTrayLite.c app.res -o AppleMusicTrayLite.exe \
  -luser32 -lshell32 -ladvapi32 -lkernel32 -lole32 -luuid -ldwmapi -lgdi32 -lgdiplus
```

---

## English

### Features

#### Minimize to System Tray
Hides to the system tray when minimized while playback continues; single-click the tray icon to restore.

#### Clean MiniPlayer Taskbar
Hides the main window and removes MiniPlayer's taskbar entry when opened, returning naturally when closed or minimized.

### Requirements

* Windows 11 22H2+ (x64)
* Apple Music from the Microsoft Store

### Usage

1. Download and run `AppleMusicTrayLite.exe` from Releases.
2. After minimizing Apple Music, right-click the tray icon to manage startup or exit.

> If Windows SmartScreen prompts on first run, click **"More info" → "Run anyway"**.

### Diagnostics

No logs are written by default. To troubleshoot, right-click the tray icon, select **"Exit Tool"**, and run:

```bat
.\AppleMusicTrayLite.exe /debug
```

After reproducing the issue, attach `%TEMP%\AppleMusicTrayLite.log` to your Issue.

### Build

**Windows** (Visual Studio x64 C++)

```bat
.\build.cmd
```

**Linux** (`mingw-w64`)

```bash
sudo apt install mingw-w64
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-gcc -O2 -municode -mwindows AppleMusicTrayLite.c app.res -o AppleMusicTrayLite.exe \
  -luser32 -lshell32 -ladvapi32 -lkernel32 -lole32 -luuid -ldwmapi -lgdi32 -lgdiplus
```

---

## Disclaimer

Unofficial independent utility, not affiliated with Apple Inc. Apple Music is a trademark of Apple Inc.
