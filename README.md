<p align="center">
  <img src="res/brand/banner/burnmail-banner.png" alt="BurnMail — Cross-Era Native Mail Client" width="100%" />
</p>

<h1 align="center">BurnMail</h1>

<p align="center">
  共享 C++20 / C11 ABI 核心的跨平台零 WebView 原生邮件客户端 Monorepo —— <b>一座活的设计语言博物馆</b>
</p>

<p align="center">
  Windows (Aero / Metro / Fluent 1.0 / Fluent 2.0) · Linux (KDE Breeze / GNOME Adwaita) · Apple (Liquid Glass / macOS Sonoma / iOS 18) · Compose Multiplatform (Android / Desktop) · TUI
</p>

---

## 简介

**BurnMail** 旨在用同一套高性能、可嵌入的原生邮件核心（`burnmail_core`），在每个操作系统与年代上都提供最地道、最原生的交互体验：

- **单一原生核心，零 WebView 依赖**：核心基于 C++20 实现，对外暴露稳定的纯 C11 ABI（`include/burnmail/*.h`），由 `libcurl` + `OpenSSL 3` + `SQLite 3` + `litehtml` + `md4c` 驱动；全平台 HTML 邮件正文均由各端原生 2D 引擎（Direct2D / DirectWrite、Qt Painter、Cairo / Pango、CoreGraphics / CoreText、Skiko / Compose Canvas）直接渲染，并支持**全平台正文自由选中复制**。
- **11 套跨年代原生设计语言全部落地**：不是换皮主题，而是为每个平台与时代分别编写原生前端，覆盖 Windows 7 到 Windows 11、Linux KDE / GNOME、Material 2 / 3 / 3 Expressive、以及 Apple macOS / iOS / iPadOS（Liquid Glass 与 Classic iOS 18 / macOS Sonoma），配备智能分发启动器与 11 套静态 / 动态 SVG 品牌图标。
- **写信即排版与离线草稿**：内置 GFM Markdown、LaTeX 公式、Typst（含跨工作区模板引用）实时编译与 HTML 优先内嵌 2x PNG 导出，接入通用 stdio JSON-RPC LSP 补全与诊断（如 `tinymist`），并支持 SQLite 离线草稿箱（含附件二进制持久化）。
- **实时推信、原生保活与 `burnmail://` 跨端安全同步**：完整实现 RFC 2177 IMAP IDLE 推送、可配置自动刷新、各平台原生通知与系统托盘/保活机制，以及 `burnmail://` 自定义 URL 协议——支持局域网一次性 AES-256-GCM 加密配对与离线 PBKDF2 PIN 加密多帧二维码，全平台账号与 OAuth 令牌无缝互通。

---

## 架构总览

```mermaid
flowchart TB
    Core["burnmail_core (C++20)<br/>IMAP / IDLE / SMTP / OAuth 2.0 / SQLite / Drafts / MIME / Markdown / Typst / LSP / Text Selection / Config Transfer"]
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
        LLaunch["BurnMail Linux 启动器"]
        LBreeze["BurnMail.Breeze (Qt 6 · KDE Breeze)"]
        LGnome["BurnMail.Gnome (GTK 4 · libadwaita)"]
        LLaunch --> LBreeze & LGnome
    end

    subgraph Apple["Apple 原生前端 (macOS / iOS / iPadOS)"]
        AMac["BurnMailMac (SwiftUI + AppKit · Liquid Glass / Sonoma)"]
        AiOS["BurnMailiOS (SwiftUI + UIKit · Liquid Glass / iOS 18)"]
    end

    subgraph CMP["Compose Multiplatform (Kotlin)"]
        JNI["burnmail_jni / cinterop"]
        CAnd["Android 13–16 (MD2 / MD3 / MD3E)"]
        CDesk["Desktop JVM (MD2 / MD3 / MD3E)"]
        JNI --> CAnd & CDesk
    end

    TUI["burnmail_tui (终端客户端)"]

    ABI --> WAero & WMetro & WF1 & WF2
    ABI --> LBreeze & LGnome
    ABI --> AMac & AiOS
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
| **Material 3 Expressive** | `composeApp`（热切） | Compose Multiplatform（弹簧物理、花瓣按钮、波浪进度条、动态色彩） | 已实现 | <img src="res/brand/eras/md3e/burnmail-md3e.svg" width="36" height="36" alt="MD3E" /> |
| **macOS Sonoma / iOS 18** | `BurnMailMac` / `BurnMailiOS`（热切） | 原生 SwiftUI + AppKit / UIKit + CoreGraphics（无泡工具栏经典样式） | 已实现 | <img src="res/brand/eras/sonoma/burnmail-sonoma.svg" width="36" height="36" alt="Sonoma" /> |
| **Liquid Glass** (macOS / iOS / iPadOS) | `BurnMailMac` / `BurnMailiOS`（热切） | 原生 SwiftUI + AppKit / UIKit + CoreGraphics（原生悬浮玻璃胶囊与分栏） | 已实现 | <img src="res/brand/eras/liquidglass/burnmail-liquidglass.svg" width="36" height="36" alt="Liquid Glass" /> |

> 每套年代图标在 `res/brand/eras/<era>/` 下均同时提供静态与动态 SVG，并可通过 `res/brand/generate_platform_icons.py` 一键重新生成 Windows `.ico/.rc`、Android Adaptive + Monochrome 图标、Apple AppIcon 与 Linux 内嵌 SVG 头文件。

---

## 核心特性

### 邮件协议、账户与离线草稿
- 完整 IMAP / SMTP 同步、多账户统一收件箱（All Inboxes）、未读 / 星标筛选、搜索、标志位切换与内联快捷回复。
- 支持 **Outlook OAuth 2.0 (XOAUTH2)** 浏览器授权登录与令牌自动刷新回写（含跨设备导入后仅凭 `refresh_token` 自动换取新 `access_token` 的兜底刷新机制）。
- 支持系统代理与直连（Bypass Proxy）切换；凭据分别存储在各平台原生安全存储中（Windows Credential Manager / Linux 凭据存储 / Apple Keychain / 移动端应用沙盒）；Windows 端本地 SQLite 缓存统一存放于 `%LOCALAPPDATA%\BurnMail\`。
- **RFC 2177 IMAP IDLE** 实时推信 + 默认 **15 分钟可配置自动刷新**（Off / 5 / 15 / 30 / 60 min）。
- **离线本地草稿箱**：全平台支持写信中途保存离线草稿（含正文、收件人、主题、格式及附件二进制 BLOB），重启或断网均可继续编辑。
- 全端支持收信附件下载另存与写信多附件发送，HTML 正文支持外链点击与内嵌 `cid:` / `data:` / 远程图片解码缓存。

### 零 WebView 渲染、全平台正文自由选中复制与 LSP
- **原生 HTML 邮件渲染**：基于 `litehtml` + 各平台原生 2D 引擎绘制，精细处理 CJK / 全角标点共享基线对齐、2x HiDPI 数学公式负基线对齐与 `list-style-position: inside` 引起的排版错位问题。
- **全平台正文自由选中复制**：由 `burnmail_core` 统一提供 UTF-8 码点二分测宽定位、CJK 跨 run 连词选词（自动停在中文标点处）、正向 / 反向拖选、跨行高亮矩形合并与智能空格 / 制表符 / 换行提取：
  - **Windows 4 端**：Aero / Metro 在 Direct2D 层实时绘制高亮，Fluent 1 / Fluent 2 通过独立透明 XAML `Canvas` 叠加实现零位图重绘 60fps 拖选，均支持拖拽划词、双击选词、`Ctrl+C` / `Ctrl+A`、原生右键菜单与 I-Beam / 手型光标。
  - **Linux 2 端**：Qt Breeze 与 GTK 4 Adwaita 均支持拖选、双击选词、原生右键菜单（`QMenu` / `GtkPopover`）与 `Ctrl+C` / `Ctrl+A`。
  - **Compose Multiplatform（Desktop / Android）**：桌面端支持鼠标直接拖选与 `Ctrl/Cmd+C` / `A`；移动端保留单指自然滚动不抢手势，支持长按（带触觉反馈）或双击选词、可拖动起止水滴手柄以及 Material 3 浮动 `Copy | Select All` 胶囊。
  - **Apple 原生端（macOS / iOS / iPadOS）**：独立轻量化高亮叠加层（拖选零重绘 CoreText），macOS 支持鼠标拖选、双击、`Cmd+C` 与右键菜单；iOS / iPadOS 支持长按 / 双击选词、可拖动 Apple 强调色起止棒棒糖手柄与毛玻璃浮动操作胶囊。
- **写信格式与公式渲染**：支持 **Markdown**（GFM 表格、GitHub Alerts、LaTeX 数学公式）、**Typst**（支持跨工作区模板 `#import` / `#set`）与 **Plain Text** 实时预览；发信时保持原生 HTML，公式自动渲染为 2x HiDPI 内嵌 PNG（Windows Direct2D、Linux / CMP、Apple 原生 CoreGraphics / CoreText）。
- **LSP 实时补全与诊断**：`burnmail_core` 内置跨平台 stdio JSON-RPC LSP 桥接，所有原生桌面前端均已接入写信编辑器；Android 端在沙盒 W^X 限制下内置 Typst 支持并提供移动端 Markdown / Typst 快捷键盘工具栏。

### `burnmail://` 自定义协议与跨端安全配置同步
- 支持注册 `burnmail://` 自定义 URL 协议（涵盖配置导入与 `burnmail://compose?to=...` 快捷写信）。
- **局域网一次性加密配对（`burnmail://pair?v=2&...`）**：二维码内不含任何凭据明文，扫码后通过临时一次性 AES-256-GCM 通道直传大体积 OAuth 令牌与账号配置，单次取走即刻自毁。
- **离线 PIN 加密多帧二维码（`burnmail://import?v=2&...`）**：使用 PBKDF2-HMAC-SHA256 + AES-256-GCM 与分片 SHA-256 校验，自动将超长 OAuth 令牌切分为清晰易扫的多帧二维码并支持乱序重组，同时兼容未加密单链 `burnmail://import?v=1&d=...`；Windows、Linux、Android 与 Apple 四端采用统一的紧凑短键 JSON 格式，双向 100% 互通。

### 跨平台通知、托盘与后台保活
- **Windows（4 端）**：`ui/Windows/Common/WindowsTrayNotifier.h` 基于 `Shell_NotifyIconW` v4 实现关窗藏托盘保活（Open / Sync Now / Quit），通过 `RtlGetVersion` 按系统版本走最原生通知机制，**零静态 WinRT 链接**，保持 Win7 SP1 兼容：
  - Windows 7 (`6.1`)：壳层气泡通知（`NIF_INFO` + `NIIF_LARGE_ICON`）
  - Windows 8 / 8.1 (`6.2/6.3`)：动态调用 `combase.dll` 发送 WinRT `ToastText02`
  - Windows 10 / 11 (`10.0+`)：动态发送 WinRT `ToastGeneric` 并自动注册开始菜单 `.lnk` 的 `PKEY_AppUserModel_ID`
- **Linux（2 端）**：
  - `QtBreeze`：`QSystemTrayIcon` 关窗藏托盘保活 + 原生 `QtDBus` 调用 `org.freedesktop.Notifications`
  - `GnomeAdwaita`：`ui/Linux/Common/LinuxDbusTrayNotifier.h` 直接通过 GLib `GDBus` 暴露 `org.kde.StatusNotifierItem`、`com.canonical.dbusmenu` 右键菜单与 `org.freedesktop.Notifications`，并在关窗时使用 `g_application_hold` 保活
- **Android 13–16（CMP）**：`BurnMailIdleService`（`foregroundServiceType="dataSync"`、`START_STICKY`、兼容 Android 15/16 `onTimeout`）、双通知通道、`BurnMailBootReceiver` 开机自启、`POST_NOTIFICATIONS` 运行时申请与 Doze 电池优化白名单入口。
- **Apple（macOS / iOS / iPadOS）与 CMP Desktop**：Apple 端接入 `UNUserNotificationCenter` 与 IMAP IDLE 推信；CMP Desktop 接入 `java.awt.SystemTray` 关窗藏托盘与通知。

---

## 目录结构

```text
BurnMail/
├── include/burnmail/            # 对外导出的纯 C11 ABI 头文件
├── src/
│   ├── cabi/                    # C ABI 封装层
│   ├── core/                    # 账户、代理、MIME、CURL 会话、取消令牌、LSP 桥接、加密配置传输
│   ├── imap/                    # IMAP 客户端与 RFC 2177 IDLE 监听
│   ├── smtp/                    # SMTP 发信客户端
│   ├── oauth/                   # OAuth 2.0 授权流程与令牌刷新
│   ├── render/                  # litehtml 布局与文本选区、Markdown (md4c) 与 Typst 后端
│   └── storage/                 # SQLite 3 本地缓存与离线草稿
├── ui/
│   ├── Common/                  # 跨原生前端共享头文件（IDLE / OAuth / LSP / 附件 / 二维码 / URI）
│   ├── Windows/                 # Launcher / Aero / Metro / Fluent1 / Fluent2 / Common
│   ├── Linux/                   # Launcher / Common (D-Bus 托盘通知) / QtBreeze / GnomeAdwaita
│   ├── Apple/                   # 原生 SwiftUI 多端工程 (macOS / iOS / iPadOS · XcodeGen)
│   └── ComposeMultiplatform/    # Android / Desktop + JNI 桥接 (burnmail_jni)
├── tools/tui/                   # 交互式终端客户端 (burnmail_tui)
├── tests/                       # 核心冒烟、选区、草稿、配对与回环 IMAP IDLE 测试 (burnmail_tests)
├── res/
│   ├── brand/                   # 静态/动态 SVG Logo、11 套年代图标、宣传 Banner 与生成脚本
│   └── windows/                 # Windows 清单与各端 .ico/.rc 资源
├── xmake.lua                    # 统一根构建脚本
└── xpack.lua                    # 多平台发行打包配置（Win10+ / Win7-8.1 msvcrt / Linux / Android）
```

---

## 构建、打包与运行

### 环境要求

- **通用**：[xmake](https://xmake.io/) >= 2.9.0
- **Windows**：Visual Studio 2022+（`clang-cl`、Windows SDK）；构建 `Fluent2`（WinUI 3）需 `nuget.exe` 自动还原 Windows App SDK 包；构建 `ui_linux_qtbreeze` 需安装 Qt 6（如 `D:\Qt\6.*`）
- **Linux**：`clang`、`pkg-config`，以及 `openssl`、`curl`、`sqlite3`、`nlohmann-json`、`md4c`、`litehtml` 系统包（或启用 `linux_musl` 使用 `zig cc/c++`）；`QtBreeze` 需 Qt 6（含 `QtWidgets`、`QtSvg`、`QtDBus`），`GnomeAdwaita` 需 `gtk4` 与 `libadwaita-1`
- **Apple（macOS / iOS / iPadOS）**：macOS + Xcode + [XcodeGen](https://github.com/yonaskolb/XcodeGen)
- **Compose Multiplatform**：JDK 17+（推荐 JDK 21）、Android SDK / NDK（用于 Android 构建）

### 1. Windows（核心、四代 UI 与智能启动器）

```powershell
# 构建核心、测试与 TUI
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

启动器支持参数：`--ui <auto|aero|metro|fluent1|fluent2|qt|cmp>`（或 `-u`）、`--no-save`、`--wait-pid <pid>`、`--print-target`、`--register-protocol`，以及直接传入 `burnmail://...` 深度链接。

### 2. Linux（智能启动器 / KDE Breeze / GNOME Adwaita）

```bash
# 使用系统包 + Clang 构建核心与 Linux 原生前端
xmake f -m release --linux_system_deps=y --build_tests=y
xmake b burnmail_core
xmake b burnmail
xmake b ui_linux_qtbreeze
xmake b ui_linux_gnome

# 运行（可通过启动器自动匹配桌面环境，GNOME 支持 --demo 离线预览模式）
./build/linux/x86_64/release/BurnMail
./build/linux/x86_64/release/BurnMail.Breeze
./build/linux/x86_64/release/BurnMail.Gnome
```

### 3. Apple 原生端（macOS / iOS / iPadOS）

在 macOS 上通过一键脚本自动构建静态 `libburnmail_core_bundle.a`（arm64）、生成 Xcode 工程并编译原生应用：

```bash
# 仅构建 macOS 原生应用 (BurnMailMac)
bash ui/Apple/scripts/build_apple.sh macos

# 仅构建 iOS / iPadOS Simulator 应用 (BurnMailiOS)
bash ui/Apple/scripts/build_apple.sh ios
```

应用内可在设置页实时切换 **Liquid Glass** 与 **macOS Sonoma / iOS 18** 两种设计年代。

### 4. Compose Multiplatform（Desktop / Android）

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

### 5. 发行打包（`xmake pack`）

仓库内置 [xpack.lua](xpack.lua)，支持按平台生成独立发行包：

```bash
# Windows 10/11 全家桶（Launcher + Aero / Metro / Fluent1 / Fluent2 / Qt / CMP）
xmake pack burnmail-win10plus

# Windows 7 SP1–8.1 经典包（Launcher + Aero / Metro，严格链接 msvcrt.dll、零 UCRT 依赖）
xmake pack burnmail-win7-81

# Linux 发行包（Launcher + GNOME / KDE / CMP，支持 AppImage）
xmake pack burnmail-linux

# Android APK 发行包
xmake pack burnmail-android
```

### 6. 核心测试

```bash
xmake f --build_tests=y
xmake b burnmail_tests
xmake r burnmail_tests
```

涵盖核心生命周期、SQLite 缓存、离线草稿、Markdown / Typst 编译、LSP 桥接、`burnmail://` 局域网配对与离线 PIN 多帧二维码、HTML 多行 UTF-8 / CJK 自由选区以及本地回环 Mock IMAP IDLE 服务器等 17 组端到端测试。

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
| `oauth.h` | Outlook OAuth 2.0 授权监听、PKCE 令牌交换与自动刷新 |
| `mail.h` | 账户管理、文件夹、邮件同步 / 查询、标志位、附件、离线草稿与 IMAP IDLE 监听 |
| `html_render.h` | 基于 `litehtml` 的 HTML 布局、绘制命令流、链接命中与正文自由选区计算 |
| `markdown.h` | GFM Markdown、Alerts 与 LaTeX 公式编译 |
| `typst.h` | Typst 编译后端（支持跨工作区模板与 2x PNG 公式内嵌） |
| `lsp.h` | 通用 stdio JSON-RPC LSP 客户端桥接 |
| `config_transfer.h` | `burnmail://` 局域网一次性 AES-256-GCM 配对与离线 PBKDF2 PIN 多帧二维码编解码 |

---

## 路线图

- [x] 全平台共享 C++20 / C11 ABI 核心（IMAP / IDLE / SMTP / OAuth 2.0 / SQLite / Drafts / Markdown / Typst / LSP）
- [x] Windows 四代原生前端（Aero / Metro / Fluent 1.0 / Fluent 2.0）与智能启动器
- [x] Linux 双原生前端（KDE Qt 6 Breeze / GNOME GTK 4 Adwaita）与智能启动器
- [x] Compose Multiplatform（Desktop / Android · MD2 / MD3 / MD3E）
- [x] Apple 原生前端（macOS / iOS / iPadOS · Liquid Glass & macOS Sonoma / iOS 18 双年代）
- [x] 全平台零 WebView 正文自由选中复制与 `burnmail://` 加密扫码同步
- [x] 多平台 `xpack` 发行打包配置（Win10+ / Win7-8.1 msvcrt / Linux AppImage / Android）
- [ ] GitHub Actions 自动化多平台构建与 Release 发布流水线
- [ ] JMAP 协议后端与 PGP / S/MIME 端到端邮件加密支持
- [ ] 开源许可证选型与更多跨平台实机截图展示
