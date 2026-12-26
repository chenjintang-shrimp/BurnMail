<p align="center">
  <img src="res/brand/banner/burnmail-banner.png" alt="BurnMail — Cross-Era Native Mail Client" width="100%" />
</p>

<h1 align="center">BurnMail</h1>

<p align="center">
  共享 C++20 / C11 ABI 核心的跨平台原生邮件客户端 Monorepo —— <b>一座活的设计语言博物馆</b>
</p>

<p align="center">
  Windows Aero / Metro (WP) / Fluent 1.0 / Fluent 2.0 · Linux KDE Breeze / GNOME Adwaita · Compose Multiplatform (Android / Desktop / iOS) · TUI
</p>

---

## 简介

**BurnMail** 旨在用同一套高性能、可嵌入的原生邮件核心（`burnmail_core`），在每个操作系统与年代上都提供最地道、最原生的交互体验：

- **单一原生核心，零 WebView 依赖**：基于 C++20 实现，对外暴露稳定的纯 C11 ABI（`include/burnmail/*.h`），由 `libcurl` + `OpenSSL 3` + `SQLite 3` + `litehtml` + `md4c` 驱动；所有桌面端 HTML 邮件正文均由平台原生绘图引擎（Direct2D / DirectWrite、Qt Painter、Cairo / Pango、Skiko / Canvas）直接光栅化。
- **跨年代原生设计语言**：不是换皮主题，而是为每个平台与时代分别编写原生前端，并配备智能时代分发启动器与 11 套专属静态 / 动态 SVG 品牌图标。
- **写信即排版与离线草稿**：内置 GFM Markdown、LaTeX 公式、Typst（含跨工作区模板引用）实时编译与 HTML 优先内嵌 PNG 导出，接入通用 stdio JSON-RPC LSP 补全与诊断（如 `tinymist`），并支持 SQLite 离线草稿箱（含附件二进制持久化）。
- **实时推信、原生保活与 `burnmail://` 扫码同步**：完整实现 RFC 2177 IMAP IDLE 推送、15 分钟可配自动刷新、各平台原生通知与系统托盘/保活机制，以及 `burnmail://` 自定义协议——支持局域网一次性 AES-256-GCM 加密直传与离线 PIN 加密多帧二维码跨端同步。

---

## 架构总览

```mermaid
flowchart TB
    Core["burnmail_core (C++20)<br/>IMAP / IDLE / SMTP / OAuth 2.0 / SQLite / MIME / Markdown / Typst / LSP"]
    ABI["纯 C11 ABI (include/burnmail/*.h)"]
    Core --> ABI

    subgraph Win["Windows 原生前端 (Win7 SP1 – Win11)"]
        WLaunch["BurnMail.exe 智能启动器"]
        WAero["BurnMail.Aero (Vista / 7 · Win32 + D2D)"]
        WMetro["BurnMail.Metro (8 / 8.1 · 含 WP/W10M 变身)"]
        WF1["BurnMail.Fluent1 (10 · XAML Islands)"]
        WF2["BurnMail.Fluent2 (11 · WinUI 3)"]
        WLaunch --> WAero & WMetro & WF1 & WF2
    end

    subgraph Linux["Linux 原生前端"]
        LBreeze["BurnMail.Breeze (Qt 6 · KDE Breeze)"]
        LGnome["BurnMail.Gnome (GTK 4 · libadwaita)"]
    end

    subgraph CMP["Compose Multiplatform (Kotlin)"]
        JNI["burnmail_jni / cinterop"]
        CAnd["Android 13–16 (MD2 / MD3 / MD3E)"]
        CDesk["Desktop JVM (MD2 / MD3 / MD3E)"]
        CIOS["iOS (框架与 cinterop 就绪)"]
        JNI --> CAnd & CDesk & CIOS
    end

    TUI["burnmail_tui (终端客户端)"]

    ABI --> WAero & WMetro & WF1 & WF2
    ABI --> LBreeze & LGnome
    ABI --> JNI
    ABI --> TUI
```

---

## 平台前端与 11 套年代专属图标

| 平台 / 设计语言 | 目标名 / 形态 | 实现技术栈 | 状态 | 专属图标 |
| :--- | :--- | :--- | :--- | :---: |
| **Windows Aero** (Vista / 7) | `ui_windows_aero` | Win32 + DWM + Direct2D / DirectWrite | 已实现 | <img src="res/brand/eras/aero/burnmail-aero.svg" width="36" height="36" alt="Aero" /> |
| **Windows Metro** (8 / 8.1 + WP / W10M) | `ui_windows_metro` | Win32 + Direct2D（窄屏自动变身手机端） | 已实现 | <img src="res/brand/eras/metro/burnmail-metro.svg" width="36" height="36" alt="Metro" /> |
| **Windows Fluent 1.0** (10) | `ui_windows_fluent1` | Win32 + UWP XAML Islands / C++/WinRT | 已实现 | <img src="res/brand/eras/fluent1/burnmail-fluent1.svg" width="36" height="36" alt="Fluent 1" /> |
| **Windows Fluent 2.0** (11) | `ui_windows_fluent2` | WinUI 3 / Windows App SDK 1.6 / C++/WinRT | 已实现 | <img src="res/brand/eras/fluent2/burnmail-fluent2.svg" width="36" height="36" alt="Fluent 2" /> |
| **KDE Breeze** (Linux / Windows) | `ui_linux_qtbreeze` | Qt 6 Widgets / SVG / QtDBus（纯 xmake 构建） | 已实现 | <img src="res/brand/eras/breeze/burnmail-breeze.svg" width="36" height="36" alt="Breeze" /> |
| **GNOME Adwaita** (Linux) | `ui_linux_gnome` | GTK 4 + libadwaita + Cairo / Pango + GDBus | 已实现 | <img src="res/brand/eras/adwaita/burnmail-adwaita.svg" width="36" height="36" alt="Adwaita" /> |
| **Material Design 2** | `composeApp`（热切） | Compose Multiplatform（经典 Gmail / Reply 阴影卡片） | 已实现 | <img src="res/brand/eras/md2/burnmail-md2.svg" width="36" height="36" alt="MD2" /> |
| **Material 3 Standard** | `composeApp`（热切） | Compose Multiplatform（M3 基线色调层级） | 已实现 | <img src="res/brand/eras/md3/burnmail-md3.svg" width="36" height="36" alt="MD3" /> |
| **Material 3 Expressive** | `composeApp`（热切） | Compose Multiplatform（弹簧物理、波浪花瓣按钮、动态色彩） | 已实现 | <img src="res/brand/eras/md3e/burnmail-md3e.svg" width="36" height="36" alt="MD3E" /> |
| **macOS Sonoma / iOS 18** | 图标已就绪 | 预留 Apple 原生前端 | 图标预置 | <img src="res/brand/eras/sonoma/burnmail-sonoma.svg" width="36" height="36" alt="Sonoma" /> |
| **Liquid Glass** (macOS / iOS) | 图标已就绪 | 预留 Apple 原生前端 | 图标预置 | <img src="res/brand/eras/liquidglass/burnmail-liquidglass.svg" width="36" height="36" alt="Liquid Glass" /> |

> 每套年代图标在 `res/brand/eras/<era>/` 下均同时提供静态与动态 SVG，并可通过 `res/brand/generate_platform_icons.py` 一键重新生成 Windows `.ico/.rc`、Android Adaptive + Monochrome 图标、iOS 1024px AppIcon 与 Linux 内嵌 SVG 头文件。

---

## 核心特性

### 邮件协议与账户
- 完整 IMAP / SMTP 同步、多账户统一收件箱（All Inboxes）、未读 / 星标筛选、搜索、标志位切换与内联快捷回复。
- 支持 **Outlook OAuth 2.0 (XOAUTH2)** 浏览器授权登录与 token 自动刷新回写（`consumers` / 多租户兼容）。
- 支持系统代理与直连（Bypass Proxy）切换；凭据分别存储在各平台原生安全存储中（Windows Credential Manager / Linux 凭据存储 / 移动端应用沙盒）。
- **RFC 2177 IMAP IDLE** 实时推信 + 默认 **15 分钟可配置自动刷新**（Off / 5 / 15 / 30 / 60 min）。
- 全端支持收信附件下载另存与写信多附件发送，HTML 正文支持外链点击与内嵌 / 远程图片解码缓存。

### 富文本排版与 LSP
- **HTML 邮件渲染**：基于 `litehtml` + 各平台原生 2D 引擎渲染，已处理 CJK / 全角标点基线对齐与 `list-style-position: inside` 引起的分数错位问题。
- **写信格式**：支持 **Markdown**（GFM 表格、GitHub Alerts、LaTeX 数学公式）、**Typst**（支持跨工作区模板 `#import` / `#set`）与 **Plain Text**，并可在编辑器中实时预览。
- **发信兼容**：正文尽量保持原生 HTML，公式自动渲染为带白底的 2x HiDPI 内嵌 PNG（`multipart/related` + `cid:`），兼容主流暗色/亮色邮件客户端。
- **LSP 实时补全与诊断**：`burnmail_core` 内置跨平台 stdio JSON-RPC LSP 桥接，所有六大原生桌面前端均已接入写信编辑器；Android 端通过 `jniLibs/arm64-v8a/libtypst_cli.so` 在沙盒 W^X 限制下内置 Typst 0.15.1 支持，并提供移动端 Markdown / Typst 快捷键盘工具栏。

### 跨平台通知、托盘与后台保活
- **Windows（4 端）**：`ui/Windows/Common/WindowsTrayNotifier.h` 基于 `Shell_NotifyIconW` v4 与隐藏 `HWND_MESSAGE` 辅助窗口实现关窗藏托盘保活（Open / Sync Now / Quit）；通过 `RtlGetVersion` 按系统年代走最原生通知机制，**零静态 WinRT 链接**，保持 Win7 SP1 二进制兼容：
  - Windows 7 (`6.1`)：壳层气泡通知（`NIF_INFO` + `NIIF_LARGE_ICON`）
  - Windows 8 / 8.1 (`6.2/6.3`)：动态调用 `combase.dll` 发送 WinRT `ToastText02`
  - Windows 10 / 11 (`10.0+`)：动态发送 WinRT `ToastGeneric` 并自动注册开始菜单 `.lnk` 的 `PKEY_AppUserModel_ID`
- **Linux（2 端）**：
  - `QtBreeze`：`QSystemTrayIcon` 关窗藏托盘保活 + 原生 `QtDBus` 调用 `org.freedesktop.Notifications`
  - `GnomeAdwaita`：`ui/Linux/Common/LinuxDbusTrayNotifier.h` 直接通过 GLib `GDBus` 暴露 `org.kde.StatusNotifierItem`、`com.canonical.dbusmenu` 右键菜单与 `org.freedesktop.Notifications`，并在关窗时使用 `g_application_hold` 维持 GTK 4 进程保活
- **Android 13–16（CMP）**：`BurnMailIdleService`（`foregroundServiceType="dataSync"`、`START_STICKY`、兼容 Android 15/16 `onTimeout` 规范）、双通知通道（低优先级常驻通道 `burnmail_idle_service` 与高优先级横幅通道 `burnmail_new_mail`）、`BurnMailBootReceiver` 开机与更新自启、`POST_NOTIFICATIONS` 运行时申请与 Doze 电池优化白名单入口。
- **CMP Desktop & iOS**：Desktop JVM 接入 `java.awt.SystemTray` 关窗藏托盘与通知；iOS 接入 `UNUserNotificationCenter`；设置界面内提供保活开关与 **Test Notification** 实测按钮。

---

## 目录结构

```text
BurnMail/
├── include/burnmail/            # 对外导出的纯 C11 ABI 头文件
├── src/
│   ├── cabi/                    # C ABI 封装层
│   ├── core/                    # 账户、代理、MIME、CURL 会话、取消令牌、LSP 桥接
│   ├── imap/                    # IMAP 客户端与 RFC 2177 IDLE 监听
│   ├── smtp/                    # SMTP 发信客户端
│   ├── oauth/                   # OAuth 2.0 授权流程与令牌刷新
│   ├── render/                  # litehtml 布局、Markdown (md4c) 与 Typst 后端
│   └── storage/                 # SQLite 3 本地缓存
├── ui/
│   ├── Common/                  # 跨原生前端共享头文件（IDLE / OAuth / LSP / 附件 / 图片缓存）
│   ├── Windows/                 # Launcher / Aero / Metro / Fluent1 / Fluent2 / Common
│   ├── Linux/                   # Common (D-Bus 托盘通知) / QtBreeze / GnomeAdwaita
│   └── ComposeMultiplatform/    # Android / Desktop / iOS + JNI 桥接 (burnmail_jni)
├── tools/tui/                   # 交互式终端客户端 (burnmail_tui)
├── tests/                       # 核心冒烟与回环协议测试 (burnmail_tests)
├── res/
│   ├── brand/                   # 静态/动态 SVG Logo、11 套年代图标与生成脚本
│   └── windows/                 # Windows 清单与各端 .ico/.rc 资源
└── xmake.lua                    # 统一根构建脚本
```

---

## 构建与运行

### 环境要求

- **通用**：[xmake](https://xmake.io/) >= 2.9.0
- **Windows**：Visual Studio 2022（toolset `14.44`、`clang-cl`、Windows SDK）；构建 `Fluent2`（WinUI 3）需 `nuget.exe` 自动还原 Windows App SDK 包；构建 `ui_linux_qtbreeze` 需安装 Qt 6（如 `D:\Qt\6.*`）
- **Linux**：`clang`、`pkg-config`，以及 `openssl`、`curl`、`sqlite3`、`nlohmann-json`、`md4c`、`litehtml` 系统包（或启用 `linux_musl` 使用 `zig cc/c++`）；`QtBreeze` 需 Qt 6（含 `QtWidgets`、`QtSvg`、`QtDBus`），`GnomeAdwaita` 需 `gtk4` 与 `libadwaita-1`
- **Compose Multiplatform**：JDK 17+（推荐 JDK 21）、Android SDK / NDK（用于 Android 构建）

### 1. Windows（核心、四代 UI 与智能启动器）

```powershell
# 构建核心、测试与 TUI（每个 target 单独调用）
xmake f -m release --build_tests=y --build_tui=y
xmake b burnmail_core
xmake b burnmail_tests
xmake b burnmail_tui

# 构建智能启动器与四代原生 UI
xmake b burnmail
xmake b ui_windows_aero
xmake b ui_windows_metro
xmake b ui_windows_fluent1
xmake b ui_windows_fluent2

# 运行智能启动器（自动识别系统版本，也可手动切换并写入注册表记忆）
xmake r burnmail
.\build\windows\x64\release\BurnMail.exe --ui aero
.\build\windows\x64\release\BurnMail.exe --ui metro
.\build\windows\x64\release\BurnMail.exe --ui fluent1
.\build\windows\x64\release\BurnMail.exe --ui fluent2
```

启动器支持的命令行参数：`--ui <auto|aero|metro|fluent1|fluent2>`（或 `-u`）、`--no-save`（临时启动不修改默认记忆）、`--print-target`（仅打印匹配的可执行文件路径）。

### 2. Linux（KDE Breeze / GNOME Adwaita）

```bash
# 使用系统包 + Clang 构建核心与 Linux 原生前端
xmake f -m release --linux_system_deps=y --build_tests=y
xmake b burnmail_core
xmake b ui_linux_qtbreeze
xmake b ui_linux_gnome

# 运行（GNOME 支持 --demo 离线预览模式）
./build/linux/x86_64/release/BurnMail.Breeze
./build/linux/x86_64/release/BurnMail.Gnome

# 可选：使用 zig cc/c++ 针对 x86_64-linux-musl 构建核心 / CLI
xmake f -m release --linux_musl=y
xmake b burnmail_core
```

### 3. Compose Multiplatform（Desktop / Android / iOS）

```powershell
# 先构建当前平台的 JNI 桥接库
xmake b burnmail_jni

# 进入 CMP 子工程
cd ui\ComposeMultiplatform

# Desktop JVM 冒烟测试与启动（支持 --style=md2 | md3 | md3e）
.\gradlew.bat :composeApp:run --args="--smoke-test"
.\gradlew.bat :composeApp:run --args="--style=md3e"

# Android Debug APK 构建
.\gradlew.bat :composeApp:assembleDebug
```

iOS 目标（在 macOS 上）：

```bash
cd ui/ComposeMultiplatform
./gradlew :composeApp:linkDebugFrameworkIosSimulatorArm64
```

### 4. 核心测试

```bash
xmake f --build_tests=y
xmake b burnmail_tests
xmake r burnmail_tests
```

包含核心生命周期、缓存、Markdown / Typst 编译、LSP 桥接以及本地回环 Mock IMAP IDLE 服务器等端到端测试。

---

## 便携工具发现（Typst / LSP）

当未显式指定二进制路径时，核心会按以下顺序自动发现 `typst` 与 LSP（如 `tinymist`）：

1. 显式配置路径或环境变量（如 Android 端的 `BURNMAIL_TYPST_BIN`）
2. 系统 `PATH`
3. 应用目录或工作目录下的便携路径 `./Tools/typst/*`、`./Tools/lsp/*`

---

## C11 ABI 模块一览

所有外部语言与前端均通过 `include/burnmail/burnmail.h` 引入以下模块：

| 头文件 | 职责 |
| :--- | :--- |
| `export.h` / `error.h` / `types.h` | 符号导出、错误码与通用基础数据结构 |
| `client.h` | 客户端实例生命周期、代理配置与令牌刷新回调 |
| `oauth.h` | Outlook OAuth 2.0 授权监听与令牌交换 |
| `mail.h` | 账户管理、文件夹、邮件同步/查询、标志位、附件与 IMAP IDLE 监听 |
| `html_render.h` | 基于 `litehtml` 的 HTML 布局与绘制命令流 |
| `markdown.h` | GFM Markdown、Alerts 与 LaTeX 公式编译 |
| `typst.h` | Typst 编译后端（支持跨工作区模板与公式 PNG 内嵌） |
| `lsp.h` | 通用 stdio JSON-RPC LSP 客户端桥接 |

---

## 路线图

- [ ] Apple 原生前端（macOS Sonoma / iOS 18 & Liquid Glass，图标资源已预置）
- [ ] 发布打包流程（Windows 安装包 / 便携版、Linux AppImage / Flatpak、Android 签名 Release APK）
- [ ] 项目级 README 实机截图画廊与开源许可证选型
