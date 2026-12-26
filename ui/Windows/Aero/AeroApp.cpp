#include "AeroApp.h"
#include "../../Common/ConfigExportWin32Dialog.h"
#include "../Common/WinAppPaths.h"
#include "../Common/WinClipboardHelper.h"
#include "../Common/WinMathPngRenderer.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <thread>

namespace BurnMail::Aero {
namespace {

constexpr UINT WM_APP_UITASK = WM_APP + 1;
constexpr UINT_PTR kAutoRefreshTimerId = 2001;

constexpr float kGlassBarH   = 29.0f;
constexpr float kStatusBarH  = 22.0f;
constexpr float kListHdrH    = 30.0f;
constexpr float kMsgRowH     = 68.0f;
constexpr float kOverlayW    = 360.0f;
constexpr float kGlassFrameW = 5.0f;

constexpr int kCmdNew      = 101;
constexpr int kCmdSync     = 102;
constexpr int kCmdReply    = 103;
constexpr int kCmdRead     = 104;
constexpr int kCmdStar     = 105;
constexpr int kCmdAccounts = 106;
constexpr int kCmdGlass    = 107;

constexpr int kEditSearchId      = 301;
constexpr int kEditComposeToId   = 302;
constexpr int kEditComposeSubjId = 303;
constexpr int kEditComposeBodyId = 304;
constexpr int kEditInlineReplyId = 305;
constexpr int kEditAccEmailId    = 306;
constexpr int kEditAccPassId     = 307;
constexpr int kEditAccImapId     = 308;
constexpr int kEditAccSmtpId     = 309;

template <typename T>
void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

bool PtIn(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

std::wstring Utf8ToW(const char* s) {
    if (!s || s[0] == '\0') return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::string GetEditUtf8(HWND edit) {
    if (!edit) return {};
    int len = GetWindowTextLengthW(edit);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len), L'\0');
    GetWindowTextW(edit, buf.data(), len + 1);
    return WToUtf8(buf);
}

void SetEditUtf8(HWND edit, const std::string& s) {
    if (!edit) return;
    SetWindowTextW(edit, Utf8ToW(s.c_str()).c_str());
}

std::string EscapeHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '\n': out += "<br/>"; break;
            case '\r': break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::wstring FormatDateShort(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%02d/%02d %02d:%02d", lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring FormatDateFull(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%04d-%02d-%02d %02d:%02d",
        lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring InitialsFor(const std::string& name) {
    std::wstring w = Utf8ToW(name.c_str());
    for (wchar_t ch : w) {
        if (ch != L' ' && ch != L'<' && ch != L'"') {
            wchar_t up = (ch >= L'a' && ch <= L'z') ? static_cast<wchar_t>(ch - L'a' + L'A') : ch;
            return std::wstring(1, up);
        }
    }
    return L"B";
}

AeroIconKind IconForFolderRole(bm_folder_role_t role) {
    switch (role) {
        case BM_FOLDER_INBOX:
        case BM_FOLDER_ALL:   return AeroIconKind::Inbox;
        case BM_FOLDER_SENT:  return AeroIconKind::Sent;
        case BM_FOLDER_TRASH: return AeroIconKind::Trash;
        default:              return AeroIconKind::Folder;
    }
}

} // namespace

AeroApp::AeroApp() {
    QueryPerformanceFrequency(&qpc_freq_);
    QueryPerformanceCounter(&qpc_last_);
    reading_fade_anim_.Snap(1.0f);
    inline_reply_anim_.Snap(0.0f);
    overlay_anim_.Snap(0.0f);
    toast_anim_.Snap(0.0f);
}

AeroApp::~AeroApp() {
    alive_->store(false, std::memory_order_release);
    tray_.Shutdown();
    idle_watch_.StopAll();
    if (client_) { bm_client_destroy(client_); client_ = nullptr; }
    DiscardDeviceResources();
    SafeRelease(tf_title_);
    SafeRelease(tf_cmd_);
    SafeRelease(tf_nav_);
    SafeRelease(tf_nav_b_);
    SafeRelease(tf_sender_);
    SafeRelease(tf_sender_b_);
    SafeRelease(tf_subject_);
    SafeRelease(tf_snippet_);
    SafeRelease(tf_caption_);
    SafeRelease(tf_reading_h_);
    SafeRelease(tf_center_);
    SafeRelease(tf_avatar_);
    SafeRelease(dwrite_);
    SafeRelease(d2d_factory_);
    if (edit_font_) DeleteObject(edit_font_);
    if (edit_subj_font_) DeleteObject(edit_subj_font_);
    if (edit_bg_brush_) DeleteObject(edit_bg_brush_);
}

bool AeroApp::CreateDeviceIndependentResources() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dwrite_)))) return false;

    auto make_tf = [&](DWRITE_FONT_WEIGHT w, float size, IDWriteTextFormat** out, bool nowrap = true) {
        dwrite_->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", out);
        if (*out) {
            (*out)->SetWordWrapping(nowrap ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
            if (nowrap) {
                DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                IDWriteInlineObject* el = nullptr;
                if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(*out, &el))) {
                    (*out)->SetTrimming(&trim, el);
                    el->Release();
                }
            }
        }
    };

    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    13.0f, &tf_title_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    12.5f, &tf_cmd_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    13.0f, &tf_nav_);
    make_tf(DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, &tf_nav_b_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    13.0f, &tf_sender_);
    make_tf(DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.0f, &tf_sender_b_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    12.5f, &tf_subject_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    11.5f, &tf_snippet_);
    make_tf(DWRITE_FONT_WEIGHT_NORMAL,    11.0f, &tf_caption_);
    make_tf(DWRITE_FONT_WEIGHT_SEMI_LIGHT,21.0f, &tf_reading_h_, false);
    make_tf(DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, &tf_center_);
    make_tf(DWRITE_FONT_WEIGHT_SEMI_BOLD, 17.0f, &tf_avatar_);

    if (tf_center_) {
        tf_center_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tf_center_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (tf_avatar_) {
        tf_avatar_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tf_avatar_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    html_canvas_.SetDWriteFactory(dwrite_);
    preview_canvas_.SetDWriteFactory(dwrite_);
    return true;
}

bool AeroApp::CreateDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
        static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top))
    );
    // Premultiplied alpha allows real Win7 DWM Glass & Win11 Acrylic blur to shine through transparent glass margins!
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * dpi_scale_,
        96.0f * dpi_scale_
    );

    HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
        rtp,
        D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &rt_
    );
    if (FAILED(hr) || !rt_) return false;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (FAILED(rt_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_))) return false;
    sys_icons_.Initialize(rt_);
    return true;
}

float AeroApp::FrameInset() const {
    if (!UseCustomTitleBar()) return 0.0f;
    return (hwnd_ && IsZoomed(hwnd_)) ? 0.0f : kGlassFrameW;
}

void AeroApp::ApplyDwmBackdropForCurrentPreset() {
    if (!hwnd_) return;
    glass_backend_ = DetectGlassBackend();

    if (glass_backend_ == GlassBackend::NativeWin7Frame) {
        // Real Windows 7 / Vista (DWM On Aero Glass OR DWM Off Win7 Basic):
        // Keep 100% native OS window chrome & titlebar without custom-drawing over it!
        MARGINS m{ 0, 0, 0, 0 };
        DwmExtendFrameIntoClientArea(hwnd_, &m);
    } else if (glass_backend_ == GlassBackend::PureDwmBlurBehind) {
        // Windows 10 / 11: per-pixel premultiplied glass over the selected backdrop mode
        MARGINS m{ -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea(hwnd_, &m);
        ApplyGlassBlurMode(hwnd_, blur_mode_);
    } else {
        MARGINS m{ 0, 0, 1, 0 };
        DwmExtendFrameIntoClientArea(hwnd_, &m);
    }
}

void AeroApp::DiscardDeviceResources() {
    sys_icons_.ReleaseAll();
    SafeRelease(brush_);
    SafeRelease(rt_);
}

void AeroApp::UpdateDpiScale() {
    UINT dpi = 96;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd_) {
        using GetDpiFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn) dpi = fn(hwnd_);
    }
    if (dpi == 96) {
        HDC hdc = GetDC(hwnd_);
        if (hdc) { dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)); ReleaseDC(hwnd_, hdc); }
    }
    dpi_scale_ = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
    if (rt_) rt_->SetDpi(96.0f * dpi_scale_, 96.0f * dpi_scale_);
}

void AeroApp::CreateNativeControls() {
    int f_px = static_cast<int>(std::round(13.5f * dpi_scale_));
    int s_px = static_cast<int>(std::round(17.5f * dpi_scale_));
    edit_font_ = CreateFontW(-f_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    edit_subj_font_ = CreateFontW(-s_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    edit_bg_brush_ = CreateSolidBrush(RGB(255, 255, 255));

    auto make_edit = [&](int id, DWORD extra, HFONT font, const wchar_t* cue, bool show) -> HWND {
        HWND h = CreateWindowExW(
            0, L"EDIT", L"",
            WS_CHILD | (show ? WS_VISIBLE : 0) | ES_AUTOHSCROLL | extra,
            0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hinst_, nullptr
        );
        if (h && font) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (h && cue) SendMessageW(h, 0x1501 /* EM_SETCUEBANNER */, TRUE, reinterpret_cast<LPARAM>(cue));
        return h;
    };

    edit_search_       = make_edit(kEditSearchId, 0, edit_font_, L"Search BurnMail (Ctrl+F)", true);
    edit_compose_to_   = make_edit(kEditComposeToId, 0, edit_font_, L"recipient@example.com", false);
    edit_compose_subj_ = make_edit(kEditComposeSubjId, 0, edit_subj_font_, L"Add a subject", false);
    edit_compose_body_ = make_edit(kEditComposeBodyId, ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL, edit_font_, nullptr, false);
    edit_inline_reply_ = make_edit(kEditInlineReplyId, ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL, edit_font_, nullptr, false);

    edit_acc_email_ = make_edit(kEditAccEmailId, 0, edit_font_, L"you@example.com", false);
    edit_acc_pass_  = make_edit(kEditAccPassId, ES_PASSWORD, edit_font_, L"App password", false);
    edit_acc_imap_  = make_edit(kEditAccImapId, 0, edit_font_, L"imap.example.com", false);
    edit_acc_smtp_  = make_edit(kEditAccSmtpId, 0, edit_font_, L"smtp.example.com", false);
}

void AeroApp::LayoutNativeControls() {
    auto place = [&](HWND h, float x, float y, float w, float h_dip, bool visible) {
        if (!h) return;
        if (!visible || w < 4.0f || h_dip < 4.0f) {
            ShowWindow(h, SW_HIDE);
            return;
        }
        MoveWindow(h,
            static_cast<int>(std::round(x * dpi_scale_)),
            static_cast<int>(std::round(y * dpi_scale_)),
            static_cast<int>(std::round(w * dpi_scale_)),
            static_cast<int>(std::round(h_dip * dpi_scale_)), TRUE);
        if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
    };

    float fx = FrameInset();
    float gbar = GlassBarH();
    float top_h = TopTotalH();
    float bot = client_h_ - fx - kStatusBarH;
    float inner_r = client_w_ - fx;

    // Windows 7 Explorer-style rounded search box on the right of the glossy Command Bar
    float search_w = std::clamp((client_w_ - fx * 2.0f) * 0.22f, 180.0f, 248.0f);
    place(edit_search_, inner_r - search_w - 4.0f, gbar + 8.0f, search_w - 28.0f, 18.0f, !overlay_open_);

    // Full-pane Compose controls (dedicated From row above To/Subject)
    float rx = fx + nav_width_ + list_width_ + 2.0f;
    float rw = std::max(220.0f, inner_r - rx);
    bool show_comp = compose_open_ && !overlay_open_;
    float comp_att_off = compose_attachments_.empty() ? 0.0f : 38.0f;
    place(edit_compose_to_,   rx + 78.0f, top_h + 92.0f,  rw - 104.0f, 22.0f, show_comp);
    place(edit_compose_subj_, rx + 24.0f, top_h + 126.0f, rw - 48.0f,  26.0f, show_comp);
    float body_top = top_h + 168.0f + comp_att_off;
    float body_h = std::max(80.0f, bot - (body_top + 10.0f));
    place(edit_compose_body_, rx + 26.0f, body_top, rw - 52.0f,  body_h, show_comp && !compose_preview_);

    // Inline Reply box inside Reading Pane
    bool show_inline = !compose_open_ && inline_reply_open_ && !overlay_open_ && inline_reply_anim_.value > 0.85f;
    float read_att_off = active_attachments_.empty() ? 0.0f : 36.0f;
    place(edit_inline_reply_, rx + 32.0f, top_h + 150.0f + read_att_off, rw - 64.0f, 88.0f, show_inline);

    // Accounts & Glass overlay Add-Account fields
    bool show_ov_inputs = overlay_open_ && overlay_add_mode_ && overlay_anim_.value > 0.96f;
    float ox = inner_r - kOverlayW * overlay_anim_.value;
    float oy = OverlayFieldsTop();
    place(edit_acc_email_, ox + 24.0f, oy + 20.0f,  kOverlayW - 48.0f, 22.0f, show_ov_inputs);
    place(edit_acc_pass_,  ox + 24.0f, oy + 70.0f,  kOverlayW - 48.0f, 22.0f, show_ov_inputs);
    place(edit_acc_imap_,  ox + 24.0f, oy + 120.0f, kOverlayW - 48.0f, 22.0f, show_ov_inputs);
    place(edit_acc_smtp_,  ox + 24.0f, oy + 170.0f, kOverlayW - 48.0f, 22.0f, show_ov_inputs);
}

bool AeroApp::Initialize(HINSTANCE hinst, int show_cmd) {
    hinst_ = hinst;
    glass_backend_ = DetectGlassBackend();
    LoadSettingsFromRegistry();
    if (!CreateDeviceIndependentResources()) return false;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &AeroApp::StaticWndProc;
    wc.hInstance = hinst_;
    wc.hIcon = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"BurnMailAeroWindowClass";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        wc.lpszClassName,
        L"BurnMail",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820,
        nullptr, nullptr, hinst_, this
    );
    if (!hwnd_) return false;

    UpdateDpiScale();
    int init_w = static_cast<int>(std::round(1280.0f * dpi_scale_));
    int init_h = static_cast<int>(std::round(820.0f * dpi_scale_));

    // Auto-select real Native Win7/Vista DWM Glass OR Live Win11 Acrylic Aero Glass!
    ApplyDwmBackdropForCurrentPreset();

    // Classic gentle Windows 7 Aero window corner curvature on Win11
    DWORD corner_pref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));

    SetWindowPos(hwnd_, nullptr, 0, 0, init_w, init_h, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
    CreateNativeControls();

    // Initialize top command buttons
    cmd_buttons_ = {
        { kCmdNew,      {}, AeroIconKind::Compose,    L"New Mail", true, 0.0f },
        { kCmdSync,     {}, AeroIconKind::Sync,       L"Sync",     true, 0.0f },
        { kCmdReply,    {}, AeroIconKind::Reply,      L"Reply",    false, 0.0f },
        { kCmdRead,     {}, AeroIconKind::MailOpen,   L"Read",     false, 0.0f },
        { kCmdStar,     {}, AeroIconKind::StarOutline,L"Flag",     false, 0.0f },
        { kCmdAccounts, {}, AeroIconKind::Accounts,   L"Accounts", true, 0.0f },
        { kCmdGlass,    {}, AeroIconKind::GlassTint,  L"Glass",    true, 0.0f }
    };

    accounts_ = LoadAccountsFromVault();
    bool direct = !accounts_.empty() && accounts_.front().direct_proxy;
    EnsureClientOpen(direct);
    for (const auto& acc : accounts_) RegisterAccountInCore(acc);
    RebuildNavItems();
    ConfigureAutoRefreshTimer(BurnMail::UiCommon::LoadAutoRefreshMinutes(), false);
    tray_.Initialize(hwnd_, hinst_, 101, L"LinCube.BurnMail.Aero", L"BurnMail", {
        [this]() { tray_.RestoreFromTray(); },
        [this]() { if (!syncing_ && client_ && !accounts_.empty()) SyncCurrentViewAsync(); },
        [this]() { really_quit_ = true; DestroyWindow(hwnd_); }
    });

    html_canvas_.SetOnImageReady([this, alive = alive_]() {
        if (!alive->load(std::memory_order_acquire)) return;
        PostUiTask([this, alive]() {
            if (!alive->load(std::memory_order_acquire) || !has_active_msg_ || compose_open_) return;
            float fx = FrameInset();
            html_canvas_.Layout(std::max(260.0f, client_w_ - fx * 2.0f - nav_width_ - list_width_ - 72.0f), true);
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    });

    ShowWindow(hwnd_, show_cmd);
    UpdateWindow(hwnd_);
    LayoutNativeControls();

    if (!accounts_.empty()) {
        status_text_ = L"Connecting...";
        for (const auto& acc : accounts_) {
            RefreshAccountFoldersAsync(acc.account_id, false);
            RefreshAccountFoldersAsync(acc.account_id, true);
        }
        RefreshMessageList();
        if (messages_.empty()) SyncCurrentViewAsync();
    } else {
        ShowToast(L"Welcome to BurnMail Aero", L"Click Accounts in the Aero bar to sign in.");
    }
    return true;
}

int AeroApp::Run() {
    auto dispatch_one = [&](MSG& msg) {
        if (msg.message == WM_KEYDOWN) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && (msg.wParam == 'N' || msg.wParam == 'F' || msg.wParam == 'R' || msg.wParam == 'Q' || msg.wParam == VK_RETURN)) {
                OnKeyDown(msg.wParam);
                return;
            }
            if (msg.wParam == VK_F5 || msg.wParam == VK_ESCAPE) {
                OnKeyDown(msg.wParam);
                return;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    };

    MSG msg{};
    for (;;) {
        if (anim_active_) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
                dispatch_one(msg);
            }
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            float dt = static_cast<float>(now.QuadPart - qpc_last_.QuadPart) / static_cast<float>(qpc_freq_.QuadPart);
            qpc_last_ = now;
            TickAnimations(dt);
            Render();
            DwmFlush();
        } else {
            BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) return static_cast<int>(msg.wParam);
            dispatch_one(msg);
        }
    }
}

void AeroApp::PostUiTask(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        ui_tasks_.push_back(std::move(fn));
    }
    if (hwnd_) PostMessageW(hwnd_, WM_APP_UITASK, 0, 0);
}

void AeroApp::DrainUiTasks() {
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        batch.swap(ui_tasks_);
    }
    for (auto& fn : batch) if (fn) fn();
}

void AeroApp::EnsureAnimLoop() {
    if (!anim_active_) {
        QueryPerformanceCounter(&qpc_last_);
        anim_active_ = true;
    }
}

void AeroApp::TickAnimations(float dt) {
    dt = std::clamp(dt, 0.0005f, 0.05f);
    bool was_ov = overlay_anim_.IsRunning();
    bool was_ir = inline_reply_anim_.IsRunning();

    bool keep = false;
    keep |= nav_sel_y_anim_.Update(dt);
    keep |= reading_fade_anim_.Update(dt);
    keep |= inline_reply_anim_.Update(dt);
    keep |= overlay_anim_.Update(dt);
    keep |= toast_anim_.Update(dt);
    keep |= nav_scroll_.Update(dt);
    keep |= list_scroll_.Update(dt);
    keep |= reading_scroll_.Update(dt);

    // Smooth 180ms Windows 7 luminous hover glow fades on Caption & Command Bar buttons!
    float glow_step = dt / 0.16f;
    for (int i = 0; i < 3; ++i) {
        float tgt = (hover_cap_ == i) ? 1.0f : 0.0f;
        if (std::fabs(cap_glow_[i] - tgt) > 0.005f) {
            cap_glow_[i] = (cap_glow_[i] < tgt) ? std::min(tgt, cap_glow_[i] + glow_step)
                                                : std::max(tgt, cap_glow_[i] - glow_step);
            keep = true;
        } else {
            cap_glow_[i] = tgt;
        }
    }
    for (auto& b : cmd_buttons_) {
        float tgt = (hover_cmd_id_ == b.id && b.enabled) ? 1.0f : 0.0f;
        if (std::fabs(b.glow - tgt) > 0.005f) {
            b.glow = (b.glow < tgt) ? std::min(tgt, b.glow + glow_step) : std::max(tgt, b.glow - glow_step);
            keep = true;
        } else {
            b.glow = tgt;
        }
    }

    if (syncing_) {
        marquee_time_ += dt;
        keep = true;
    }

    if (toast_hold_sec_ > 0.0f) {
        toast_hold_sec_ -= dt;
        if (toast_hold_sec_ <= 0.0f) toast_anim_.AnimateTo(0.0f, 0.28f);
        keep = true;
    }

    if ((was_ov && !overlay_anim_.IsRunning()) || (was_ir && !inline_reply_anim_.IsRunning())) {
        LayoutNativeControls();
    }
    if (!keep) anim_active_ = false;
}

LRESULT CALLBACK AeroApp::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AeroApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = static_cast<AeroApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<AeroApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT AeroApp::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCACTIVATE:
            if (UseCustomTitleBar()) return TRUE;
            break;
        case WM_NCPAINT:
            if (UseCustomTitleBar()) return 0;
            break;

        case WM_NCCALCSIZE:
            if (UseCustomTitleBar() && wp == TRUE) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                if (IsZoomed(hwnd_)) {
                    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{ sizeof(mi) };
                    if (GetMonitorInfoW(mon, &mi)) params->rgrc[0] = mi.rcWork;
                }
                return 0;
            }
            break;

        case WM_NCHITTEST:
        {
            if (!UseCustomTitleBar()) break;
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            int bw = static_cast<int>(std::round(6.0f * dpi_scale_));
            if (!IsZoomed(hwnd_)) {
                bool l = pt.x < wr.left + bw, r = pt.x >= wr.right - bw;
                bool t = pt.y < wr.top + bw,  b = pt.y >= wr.bottom - bw;
                if (t && l) return HTTOPLEFT;
                if (t && r) return HTTOPRIGHT;
                if (b && l) return HTBOTTOMLEFT;
                if (b && r) return HTBOTTOMRIGHT;
                if (l) return HTLEFT;
                if (r) return HTRIGHT;
                if (t) return HTTOP;
                if (b) return HTBOTTOM;
            }
            ScreenToClient(hwnd_, &pt);
            float lx = static_cast<float>(pt.x) / dpi_scale_;
            float ly = static_cast<float>(pt.y) / dpi_scale_;
            if (ly < GlassBarH() && lx < client_w_ - 122.0f) return HTCAPTION;
            return HTCLIENT;
        }

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                float fx = FrameInset();
                float top_h = TopTotalH();
                float bot = client_h_ - fx - kStatusBarH;
                if (drag_nav_split_ || drag_list_split_
                    || (std::fabs(mouse_x_ - (fx + nav_width_)) <= 5.0f && mouse_y_ >= top_h && mouse_y_ < bot)
                    || (std::fabs(mouse_x_ - (fx + nav_width_ + list_width_)) <= 5.0f && mouse_y_ >= top_h && mouse_y_ < bot)) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                if (!overlay_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument() && PtIn(html_area_rect_, mouse_x_, mouse_y_)) {
                    float lx = mouse_x_ - (html_area_rect_.left + 14.0f);
                    float ly = mouse_y_ - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
                    bool on_link = !html_selecting_ && !html_canvas_.HitTestLink(lx, ly).empty();
                    SetCursor(LoadCursorW(nullptr, on_link ? IDC_HAND : IDC_IBEAM));
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_SIZE:
        {
            UINT w = LOWORD(lp), h = HIWORD(lp);
            client_w_ = static_cast<float>(w) / dpi_scale_;
            client_h_ = static_cast<float>(h) / dpi_scale_;
            if (rt_ && w > 0 && h > 0) rt_->Resize(D2D1::SizeU(w, h));
            LayoutNativeControls();
            if (!drag_nav_split_ && !drag_list_split_) {
                float fx = FrameInset();
                float rw = std::max(260.0f, client_w_ - fx * 2.0f - nav_width_ - list_width_ - 64.0f);
                if (html_canvas_.HasDocument()) html_canvas_.Layout(rw);
                if (compose_open_ && compose_preview_ && preview_canvas_.HasDocument()) preview_canvas_.Layout(rw);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_DPICHANGED:
            UpdateDpiScale();
            if (auto* sug = reinterpret_cast<RECT*>(lp)) {
                SetWindowPos(hwnd_, nullptr, sug->left, sug->top, sug->right - sug->left, sug->bottom - sug->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(24, 34, 48));
            SetBkColor(hdc, RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(edit_bg_brush_);
        }

        case WM_COMMAND:
            if (LOWORD(wp) == kEditSearchId && HIWORD(wp) == EN_CHANGE) {
                RefreshMessageList();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (LOWORD(wp) == kEditComposeBodyId && HIWORD(wp) == EN_CHANGE) {
                ScheduleComposeLspSync();
                return 0;
            }
            break;

        case WM_TIMER:
            if (wp == kAutoRefreshTimerId) {
                if (!syncing_ && client_ && !accounts_.empty()) {
                    SyncCurrentViewAsync();
                }
                return 0;
            }
            break;

        case WM_APP_UITASK:
            DrainUiTasks();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE:
            OnMouseMove(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;
        case WM_LBUTTONDOWN:
            OnLButtonDown(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;
        case WM_LBUTTONUP:
            OnLButtonUp(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;
        case WM_LBUTTONDBLCLK:
            OnLButtonDblClk(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;
        case WM_RBUTTONUP:
        {
            float rx = static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_;
            float ry = static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_;
            if (!overlay_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument() && PtIn(html_area_rect_, rx, ry)) {
                HMENU menu = CreatePopupMenu();
                if (menu) {
                    AppendMenuW(menu, html_canvas_.HasSelection() ? MF_STRING : (MF_STRING | MF_GRAYED), 1, L"Copy\tCtrl+C");
                    AppendMenuW(menu, MF_STRING, 2, L"Select All\tCtrl+A");
                    POINT spt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                    ClientToScreen(hwnd_, &spt);
                    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, spt.x, spt.y, 0, hwnd_, nullptr);
                    DestroyMenu(menu);
                    if (cmd == 1 && html_canvas_.HasSelection()) {
                        if (BurnMail::WinCommon::CopyUtf8ToClipboard(hwnd_, html_canvas_.SelectedText())) {
                            ShowToast(L"Copied", L"Selected text copied to clipboard");
                        }
                    } else if (cmd == 2) {
                        html_canvas_.SelectAll();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            break;
        }
        case WM_MOUSEWHEEL:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd_, &pt);
            OnMouseWheel(static_cast<float>(pt.x) / dpi_scale_, static_cast<float>(pt.y) / dpi_scale_, GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }

        case WM_ERASEBKGND: return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            Render();
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_CLOSE:
            if (!really_quit_) {
                tray_.HideToTray();
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            tray_.Shutdown();
            KillTimer(hwnd_, kAutoRefreshTimerId);
            SaveSettingsToRegistry();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void AeroApp::Render() {
    if (!CreateDeviceResources()) return;
    rt_->BeginDraw();

    const auto& preset = kGlassPresets[std::clamp(glass_idx_, 0, kGlassPresetCount - 1)];
    float W = client_w_;
    float H = client_h_;
    float fx = FrameInset();
    float fw = std::max(200.0f, W - fx * 2.0f);
    float bot = H - fx - kStatusBarH;

    // Clear with transparent alpha=0 on custom glass modes so live blur shines through
    rt_->Clear(UseCustomTitleBar() ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f) : Hex(0xFFFFFF));

    if (UseCustomTitleBar()) {
        DrawAeroWindowGlass(d2d_factory_, rt_, brush_, W, H, GlassBarH(), fx, preset, glass_backend_, blur_mode_);
        DrawGlassTitleBar(preset, W);
    }

    // Paint recessed opaque Windows 7 client workspace neatly inside the glass frame
    DrawAeroCommandBar(preset, fx, fw);
    DrawNavPane(preset, fx, bot);
    DrawMessageList(preset, fx + nav_width_ + 1.0f, list_width_, bot);
    DrawReadingOrCompose(preset, fx + nav_width_ + list_width_ + 2.0f, std::max(100.0f, (fx + fw) - (fx + nav_width_ + list_width_ + 2.0f)), bot);
    DrawStatusBar(preset, fx, fw, bot);

    if (overlay_anim_.value > 0.005f) DrawAccountsOverlay(preset, W, H);
    if (toast_anim_.value > 0.005f)   DrawAeroToast(preset, W);

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

void AeroApp::DrawGlassTitleBar(const AeroGlassPreset& p, float W) {
    float fx = FrameInset();

    // Glossy Frutiger Aero blue orb app icon + soft radial Gaussian title glow (ZERO flat white box!)
    DrawAeroOrb(rt_, brush_, fx + 10.0f, kGlassBarH * 0.5f, 7.5f, 0x5CC8FF, p.accent_dark, 1.0f);

    if (!p.dark_glass) {
        DrawAeroTextGlow(rt_, fx + 50.0f, kGlassBarH * 0.5f, 42.0f, 12.0f, 0.78f);
    }
    brush_->SetColor(p.dark_glass ? Hex(0xFFFFFF) : Hex(0x0B1928));
    rt_->DrawTextW(L"BurnMail", 8, tf_title_, D2D1::RectF(fx + 23.0f, 5.5f, 220.0f, kGlassBarH), brush_);

    // Authentic flush-top unified Windows 7 Aero Glass Caption Button Housing (29 | 28 | 47, height 20px)
    float right = W - std::max(fx, 5.0f);
    float top = 0.0f;
    float bot = 20.0f;
    cap_rects_[2] = D2D1::RectF(right - 47.0f, top, right, bot);
    cap_rects_[1] = D2D1::RectF(right - 75.0f, top, right - 47.0f, bot);
    cap_rects_[0] = D2D1::RectF(right - 104.0f, top, right - 75.0f, bot);
    DrawAeroCaptionCluster(d2d_factory_, rt_, brush_, cap_rects_, cap_glow_, IsZoomed(hwnd_) != FALSE, p);
}

void AeroApp::DrawAeroCommandBar(const AeroGlassPreset& p, float fx, float fw) {
    float gbar = GlassBarH();
    float top_h = TopTotalH();
    D2D1_RECT_F bar = D2D1::RectF(fx, gbar, fx + fw, top_h);
    DrawAeroGlossRect(rt_, brush_, bar, 0.0f,
        Hex(p.cmd_top_hi), Hex(p.cmd_top_lo), Hex(p.cmd_bot_hi), Hex(p.cmd_bot_lo),
        D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.78f));

    brush_->SetColor(Hex(0xB9CBE0));
    rt_->FillRectangle(D2D1::RectF(fx, top_h - 1.0f, fx + fw, top_h), brush_);

    bool seen    = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;

    for (auto& b : cmd_buttons_) {
        if (b.id == kCmdReply || b.id == kCmdRead || b.id == kCmdStar) b.enabled = has_active_msg_;
        if (b.id == kCmdRead) {
            b.label = seen ? L"Unread" : L"Read";
            b.icon  = seen ? AeroIconKind::MailClosed : AeroIconKind::MailOpen;
        }
        if (b.id == kCmdStar) {
            b.label = starred ? L"Flagged" : L"Flag";
            b.icon  = starred ? AeroIconKind::StarFilled : AeroIconKind::StarOutline;
        }
    }

    float bx = fx + 6.0f;
    float by = gbar + 4.0f;
    float bh = 26.0f;
    for (size_t i = 0; i < cmd_buttons_.size(); ++i) {
        auto& b = cmd_buttons_[i];
        if (i == 2 || i == 5) {
            brush_->SetColor(Hex(0xB4C7DC));
            rt_->FillRectangle(D2D1::RectF(bx + 1.0f, by + 3.0f, bx + 2.0f, by + bh - 3.0f), brush_);
            brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.78f));
            rt_->FillRectangle(D2D1::RectF(bx + 2.0f, by + 3.0f, bx + 3.0f, by + bh - 3.0f), brush_);
            bx += 7.0f;
        }

        float bw = 28.0f + static_cast<float>(b.label.size()) * 6.9f + 10.0f;
        b.rect = D2D1::RectF(bx, by, bx + bw, by + bh);

        bool pressed = (pressed_cmd_id_ == b.id && b.enabled);
        float g = b.glow;
        if (pressed) {
            DrawAeroGlossRect(rt_, brush_, b.rect, 2.5f,
                Hex(0xD8EEFB), Hex(0xC0E2F8), Hex(0x98D1F4), Hex(0xB4DFF8),
                Hex(0x2C628B), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.4f),
                Hex(0x66D2FF, 0.58f));
        } else if (g > 0.01f) {
            DrawAeroGlossRect(rt_, brush_, b.rect, 2.5f,
                Hex(0xF2FAFF, g), Hex(0xDDF0FD, g), Hex(0xBBE3FB, g), Hex(0xD2ECFC, g),
                Hex(0x3C7FB1, g * 0.9f), D2D1::ColorF(1.0f, 1.0f, 1.0f, g * 0.85f),
                Hex(0x88E2FF, 0.72f * g));
        }

        float alpha = b.enabled ? 1.0f : 0.42f;
        float icx = b.rect.left + 13.5f;
        float icy = (b.rect.top + b.rect.bottom) * 0.5f;
        if (!sys_icons_.Draw(rt_, b.icon, icx, icy, 15.0f, alpha)) {
            DrawAeroIcon(d2d_factory_, rt_, brush_, b.icon, icx, icy, 14.0f, Hex(p.accent_dark, alpha), Hex(p.glass_tint, 0.45f * alpha));
        }

        brush_->SetColor(Hex(0x1B2B3C, alpha));
        rt_->DrawTextW(b.label.c_str(), static_cast<UINT32>(b.label.size()), tf_cmd_,
            D2D1::RectF(b.rect.left + 25.0f, b.rect.top + 4.5f, b.rect.right - 5.0f, b.rect.bottom), brush_);

        bx += bw + 2.0f;
    }

    if (!overlay_open_) {
        float search_w = std::clamp(fw * 0.22f, 180.0f, 248.0f);
        D2D1_RECT_F sr = D2D1::RectF(fx + fw - search_w - 6.0f, gbar + 5.0f, fx + fw - 6.0f, gbar + 29.0f);
        bool focused = (GetFocus() == edit_search_);
        brush_->SetColor(Hex(0xFFFFFF));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(sr, 2.0f, 2.0f), brush_);
        brush_->SetColor(focused ? Hex(0x3C7FB1) : Hex(0xABBFD6));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(sr, 2.0f, 2.0f), brush_, 1.0f);
        if (!sys_icons_.Draw(rt_, AeroIconKind::Search, sr.right - 13.0f, (sr.top + sr.bottom) * 0.5f, 14.0f, 1.0f)) {
            DrawAeroIcon(d2d_factory_, rt_, brush_, AeroIconKind::Search, sr.right - 13.0f, (sr.top + sr.bottom) * 0.5f, 12.5f, Hex(p.accent), Hex(p.glass_tint, 0.35f));
        }
    }
}

void AeroApp::DrawNavPane(const AeroGlassPreset& p, float fx, float bot) {
    float top_h = TopTotalH();
    brush_->SetColor(Hex(p.nav_bg));
    rt_->FillRectangle(D2D1::RectF(fx, top_h, fx + nav_width_, bot), brush_);

    brush_->SetColor(Hex(0xC5D5E8));
    rt_->FillRectangle(D2D1::RectF(fx + nav_width_, top_h, fx + nav_width_ + 1.0f, bot), brush_);

    rt_->PushAxisAlignedClip(D2D1::RectF(fx, top_h, fx + nav_width_, bot), D2D1_ANTIALIAS_MODE_ALIASED);

    float list_top = top_h + 4.0f;
    float y = list_top - nav_scroll_.pos;

    int selected_i = -1;
    for (size_t i = 0; i < nav_items_.size(); ++i) {
        auto& item = nav_items_[i];
        float row_h = item.is_account ? 22.0f : 24.0f;
        item.rect = D2D1::RectF(fx + 4.0f, y, fx + nav_width_ - 4.0f, y + row_h);

        bool sel = false;
        if (item.is_unified && active_nav_.is_unified) sel = true;
        else if (!item.is_unified && !active_nav_.is_unified && !item.is_account
                 && item.account_id == active_nav_.account_id && item.folder_id == active_nav_.folder_id) sel = true;
        if (sel) selected_i = static_cast<int>(i);
        y += row_h + (item.is_unified ? 4.0f : 1.0f);
    }

    if (selected_i >= 0) {
        float target_rel_y = nav_items_[static_cast<size_t>(selected_i)].rect.top - list_top + nav_scroll_.pos;
        if (!nav_sel_anim_init_) {
            nav_sel_y_anim_.Snap(target_rel_y);
            nav_sel_anim_init_ = true;
        } else if (std::fabs(nav_sel_y_anim_.target - target_rel_y) > 0.5f) {
            nav_sel_y_anim_.AnimateTo(target_rel_y, 0.22f);
            EnsureAnimLoop();
        }
        float draw_y = list_top - nav_scroll_.pos + nav_sel_y_anim_.value;
        DrawAeroGlossRect(rt_, brush_, D2D1::RectF(fx + 4.0f, draw_y, fx + nav_width_ - 4.0f, draw_y + 24.0f), 2.5f,
            Hex(0xE8F3FE), Hex(0xD7EAFC), Hex(0xC1DDFB), Hex(0xCFE6FC),
            Hex(0x7DA2CE), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.78f),
            Hex(0xA4E4FF, 0.45f));
    }

    for (size_t i = 0; i < nav_items_.size(); ++i) {
        const auto& item = nav_items_[i];
        bool hov = (static_cast<int>(i) == hover_nav_idx_ && static_cast<int>(i) != selected_i && !item.is_account);
        if (hov) {
            DrawAeroGlossRect(rt_, brush_, item.rect, 2.5f,
                Hex(0xF6FAFF), Hex(0xEBF4FE), Hex(0xE1EFFD), Hex(0xEAF3FE),
                Hex(0xB8D6FB), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                Hex(0xB8E8FF, 0.35f));
        }

        if (item.is_account) {
            brush_->SetColor(Hex(0x4E6680));
            rt_->DrawTextW(item.label.c_str(), static_cast<UINT32>(item.label.size()), tf_nav_b_,
                D2D1::RectF(item.rect.left + 6.0f, item.rect.top + 3.0f, item.rect.right - 4.0f, item.rect.bottom), brush_);
        } else {
            float ix = item.rect.left + (item.indent > 0 ? 18.0f : 12.0f);
            float iy = (item.rect.top + item.rect.bottom) * 0.5f;
            AeroIconKind fk = IconForFolderRole(item.role);
            if (!sys_icons_.Draw(rt_, fk, ix, iy, 15.0f, 1.0f)) {
                DrawAeroIcon(d2d_factory_, rt_, brush_, fk, ix, iy, 13.5f, Hex(p.accent_dark), Hex(p.glass_tint, 0.45f));
            }
            brush_->SetColor(Hex(0x162433));
            rt_->DrawTextW(item.label.c_str(), static_cast<UINT32>(item.label.size()),
                (static_cast<int>(i) == selected_i) ? tf_nav_b_ : tf_nav_,
                D2D1::RectF(ix + 12.0f, item.rect.top + 3.5f, item.rect.right - 6.0f, item.rect.bottom), brush_);
        }
    }

    float total_h = (y + nav_scroll_.pos) - list_top;
    nav_scroll_.Clamp(std::max(0.0f, total_h - (bot - list_top)));
    if (nav_scroll_.max_pos > 1.0f) {
        D2D1_RECT_F sbr = D2D1::RectF(fx + nav_width_ - 14.0f, top_h, fx + nav_width_, bot);
        DrawAeroScrollbar(rt_, brush_, sbr.left, sbr.top, 14.0f, bot - top_h,
            nav_scroll_.pos, nav_scroll_.max_pos, total_h, PtIn(sbr, mouse_x_, mouse_y_));
    }
    rt_->PopAxisAlignedClip();
}

void AeroApp::DrawAeroMarqueeBar(float x, float y, float w, float h) {
    // Windows 7 aero.msstyles PROGRESS (marquee): light recessed gray trough,
    // saturated glossy #06B025 green block with short tapered ends.
    D2D1_RECT_F track = D2D1::RectF(x, y, x + w, y + h);
    D2D1_GRADIENT_STOP tr_stops[3] = {
        { 0.00f, Hex(0xDADADA) },
        { 0.45f, Hex(0xE9E9E9) },
        { 1.00f, Hex(0xF3F3F3) }
    };
    ID2D1GradientStopCollection* tr_sc = nullptr;
    if (SUCCEEDED(rt_->CreateGradientStopCollection(tr_stops, 3, &tr_sc)) && tr_sc) {
        ID2D1LinearGradientBrush* lgb = nullptr;
        if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, y + h)),
                tr_sc, &lgb)) && lgb) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect(track, 2.0f, 2.0f), lgb);
            lgb->Release();
        }
        tr_sc->Release();
    }

    // Inner white bottom/side highlight of the recessed trough
    brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f));
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 1.5f, y + 1.5f, x + w - 1.5f, y + h - 1.5f), 1.5f, 1.5f), brush_, 1.0f);

    rt_->PushAxisAlignedClip(D2D1::RectF(x + 1.0f, y + 1.0f, x + w - 1.0f, y + h - 1.0f), D2D1_ANTIALIAS_MODE_ALIASED);
    float seg_w = std::clamp(w * 0.30f, 72.0f, 180.0f);
    float phase = std::fmod(marquee_time_ * 0.55f, 1.0f);
    float sx = x - seg_w + phase * (w + seg_w);
    D2D1_RECT_F seg = D2D1::RectF(sx, y + 1.0f, sx + seg_w, y + h - 1.0f);

    // Horizontal opacity mask: tapered ends (~18%), fully solid body
    D2D1_GRADIENT_STOP mask_stops[4] = {
        { 0.00f, D2D1::ColorF(0, 0, 0, 0.0f) },
        { 0.18f, D2D1::ColorF(0, 0, 0, 1.0f) },
        { 0.82f, D2D1::ColorF(0, 0, 0, 1.0f) },
        { 1.00f, D2D1::ColorF(0, 0, 0, 0.0f) }
    };
    // Vertical Win7 glossy green: bright upper sheen, crisp midline, deep saturated base
    D2D1_GRADIENT_STOP fill_stops[5] = {
        { 0.00f, Hex(0xC9F4C1) },
        { 0.42f, Hex(0x6FDB68) },
        { 0.48f, Hex(0x2BC52A) },
        { 0.85f, Hex(0x06B025) },
        { 1.00f, Hex(0x1DBA34) }
    };
    ID2D1GradientStopCollection* m_sc = nullptr;
    ID2D1GradientStopCollection* f_sc = nullptr;
    ID2D1LinearGradientBrush* mask = nullptr;
    ID2D1LinearGradientBrush* fill = nullptr;
    ID2D1Layer* layer = nullptr;
    if (SUCCEEDED(rt_->CreateGradientStopCollection(mask_stops, 4, &m_sc)) && m_sc
        && SUCCEEDED(rt_->CreateGradientStopCollection(fill_stops, 5, &f_sc)) && f_sc
        && SUCCEEDED(rt_->CreateLinearGradientBrush(
               D2D1::LinearGradientBrushProperties(D2D1::Point2F(seg.left, y), D2D1::Point2F(seg.right, y)), m_sc, &mask)) && mask
        && SUCCEEDED(rt_->CreateLinearGradientBrush(
               D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, seg.top), D2D1::Point2F(x, seg.bottom)), f_sc, &fill)) && fill
        && SUCCEEDED(rt_->CreateLayer(nullptr, &layer)) && layer) {
        rt_->PushLayer(D2D1::LayerParameters(seg, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                             D2D1::IdentityMatrix(), 1.0f, mask), layer);
        rt_->FillRectangle(seg, fill);

        // Win7 sweeping shine: a soft white light band gliding through the green block
        float shine_w = seg_w * 0.45f;
        float sp = std::fmod(marquee_time_ * 1.35f, 1.0f);
        float shx = seg.left - shine_w + sp * (seg_w + shine_w);
        D2D1_GRADIENT_STOP sh_stops[3] = {
            { 0.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) },
            { 0.50f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.62f) },
            { 1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) }
        };
        ID2D1GradientStopCollection* sh_sc = nullptr;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(sh_stops, 3, &sh_sc)) && sh_sc) {
            ID2D1LinearGradientBrush* shb = nullptr;
            if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(shx, y), D2D1::Point2F(shx + shine_w, y)),
                    sh_sc, &shb)) && shb) {
                rt_->FillRectangle(D2D1::RectF(shx, seg.top, shx + shine_w, seg.bottom), shb);
                shb->Release();
            }
            sh_sc->Release();
        }
        rt_->PopLayer();
    }
    SafeRelease(layer);
    SafeRelease(fill);
    SafeRelease(mask);
    SafeRelease(f_sc);
    SafeRelease(m_sc);
    rt_->PopAxisAlignedClip();

    // Crisp outer trough border
    brush_->SetColor(Hex(0xB2B2B2));
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x + 0.5f, y + 0.5f, x + w - 0.5f, y + h - 0.5f), 2.5f, 2.5f), brush_, 1.0f);
}

void AeroApp::DrawMessageList(const AeroGlassPreset& p, float list_x, float list_w, float bot) {
    float top_h = TopTotalH();
    brush_->SetColor(Hex(0xFFFFFF));
    rt_->FillRectangle(D2D1::RectF(list_x, top_h, list_x + list_w, bot), brush_);

    brush_->SetColor(Hex(0xC5D5E8));
    rt_->FillRectangle(D2D1::RectF(list_x + list_w, top_h, list_x + list_w + 1.0f, bot), brush_);

    // Smooth Windows 7 list header strip (continuous soft gradient, ZERO harsh midpoint cut!)
    float hdr_h = kListHdrH;
    {
        D2D1_GRADIENT_STOP hstops[2] = { { 0.0f, Hex(0xFFFFFF) }, { 1.0f, Hex(0xF1F5FA) } };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(hstops, 2, &sc)) && sc) {
            ID2D1LinearGradientBrush* lgb = nullptr;
            if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(list_x, top_h), D2D1::Point2F(list_x, top_h + hdr_h)),
                    sc, &lgb)) && lgb) {
                rt_->FillRectangle(D2D1::RectF(list_x, top_h, list_x + list_w, top_h + hdr_h), lgb);
                lgb->Release();
            }
            sc->Release();
        }
    }
    brush_->SetColor(Hex(0xD3DFED));
    rt_->FillRectangle(D2D1::RectF(list_x, top_h + hdr_h - 1.0f, list_x + list_w, top_h + hdr_h), brush_);

    const wchar_t* flabels[3] = { L"All", L"Unread", L"Flagged" };
    float fx = list_x + 6.0f;
    for (int i = 0; i < 3; ++i) {
        float fw = (i == 0) ? 40.0f : (i == 1 ? 58.0f : 62.0f);
        filter_rects_[i] = D2D1::RectF(fx, top_h + 3.5f, fx + fw, top_h + hdr_h - 3.5f);
        bool active = (static_cast<int>(filter_) == i);
        bool hov = PtIn(filter_rects_[i], mouse_x_, mouse_y_);
        if (active || hov) {
            DrawAeroGlossRect(rt_, brush_, filter_rects_[i], 2.5f,
                active ? Hex(0xF2F9FF) : Hex(0xF8FCFF),
                active ? Hex(0xDCEEFD) : Hex(0xEDF6FE),
                active ? Hex(0xC2E2FC) : Hex(0xDFEFFD),
                active ? Hex(0xD4ECFD) : Hex(0xEAF5FE),
                active ? Hex(0x7AA4D2) : Hex(0xB8D6FB),
                D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                Hex(0xA8E4FF, active ? 0.42f : 0.28f));
        }
        brush_->SetColor(active ? Hex(p.accent_dark) : Hex(0x465A70));
        rt_->DrawTextW(flabels[i], static_cast<UINT32>(wcslen(flabels[i])), tf_center_, filter_rects_[i], brush_);
        fx += fw + 4.0f;
    }

    float items_top = top_h + hdr_h;
    if (syncing_) {
        DrawAeroMarqueeBar(list_x + 10.0f, items_top + 7.0f, list_w - 20.0f, 15.0f);
        items_top += 29.0f;
    }

    float total_h = static_cast<float>(messages_.size()) * kMsgRowH + 20.0f;
    list_scroll_.Clamp(std::max(0.0f, total_h - (bot - items_top)));
    float sb_w = (list_scroll_.max_pos > 1.0f) ? 14.0f : 0.0f;

    rt_->PushAxisAlignedClip(D2D1::RectF(list_x, items_top, list_x + list_w, bot), D2D1_ANTIALIAS_MODE_ALIASED);

    if (messages_.empty()) {
        brush_->SetColor(Hex(0x6D7F94));
        const wchar_t* txt = accounts_.empty() ? L"No account connected yet" : L"No messages in this folder";
        rt_->DrawTextW(txt, static_cast<UINT32>(wcslen(txt)), tf_sender_,
            D2D1::RectF(list_x + 18.0f, items_top + 36.0f, list_x + list_w - 18.0f, items_top + 66.0f), brush_);
    }

    bool show_badge = active_nav_.is_unified && accounts_.size() > 1;
    float content_r = list_x + list_w - sb_w;
    for (size_t i = 0; i < messages_.size(); ++i) {
        float y = items_top + static_cast<float>(i) * kMsgRowH - list_scroll_.pos;
        if (y + kMsgRowH < items_top || y > bot) continue;

        const auto& m = messages_[i];
        bool unread   = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred  = (m.flags & BM_FLAG_FLAGGED) != 0;
        bool selected = has_active_msg_ && active_msg_.account_id == m.account_id
                        && active_msg_.folder_id == m.folder_id && active_msg_.uid == m.uid;
        bool hov = (static_cast<int>(i) == hover_msg_idx_);

        D2D1_RECT_F card = D2D1::RectF(list_x + 3.0f, y + 2.0f, content_r - 3.0f, y + kMsgRowH - 2.0f);
        if (selected) {
            DrawAeroGlossRect(rt_, brush_, card, 2.5f,
                Hex(0xE8F3FE), Hex(0xD7EAFC), Hex(0xC1DDFB), Hex(0xCFE6FC),
                Hex(0x7DA2CE), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.8f),
                Hex(0xA4E4FF, 0.42f));
        } else if (hov) {
            DrawAeroGlossRect(rt_, brush_, card, 2.5f,
                Hex(0xF8FBFF), Hex(0xEDF5FE), Hex(0xE3F0FD), Hex(0xEDF5FE),
                Hex(0xB8D6FB), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                Hex(0xBCEAFF, 0.30f));
        }

        // Iconic glossy Frutiger Aero blue radial orb for unread messages!
        if (unread) {
            DrawAeroOrb(rt_, brush_, list_x + 12.0f, y + 16.0f, 4.0f, 0x5CC8FF, p.accent_dark, 1.0f);
        }

        std::wstring sender = Utf8ToW(m.from_name.empty() ? m.from_email.c_str() : m.from_name.c_str());
        std::wstring date_s = FormatDateShort(m.date_ms);
        std::wstring subj   = Utf8ToW(m.subject.c_str());
        std::wstring snip   = Utf8ToW(m.snippet.c_str());

        brush_->SetColor(Hex(0x162433));
        rt_->DrawTextW(sender.c_str(), static_cast<UINT32>(sender.size()), unread ? tf_sender_b_ : tf_sender_,
            D2D1::RectF(list_x + 21.0f, y + 6.0f, content_r - 96.0f, y + 24.0f), brush_);

        if (starred) {
            if (!sys_icons_.Draw(rt_, AeroIconKind::StarFilled, content_r - 88.0f, y + 14.0f, 13.0f, 1.0f)) {
                DrawAeroIcon(d2d_factory_, rt_, brush_, AeroIconKind::StarFilled, content_r - 88.0f, y + 14.0f, 11.5f, Hex(p.accent), Hex(p.glass_tint, 0.45f));
            }
        }

        brush_->SetColor(Hex(0x5E7287));
        rt_->DrawTextW(date_s.c_str(), static_cast<UINT32>(date_s.size()), tf_caption_,
            D2D1::RectF(content_r - 78.0f, y + 8.0f, content_r - 8.0f, y + 22.0f), brush_);

        brush_->SetColor(unread ? Hex(p.accent_dark) : Hex(0x2A3B4C));
        rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), unread ? tf_sender_b_ : tf_subject_,
            D2D1::RectF(list_x + 21.0f, y + 24.0f, content_r - 10.0f, y + 41.0f), brush_);

        brush_->SetColor(Hex(0x6D7F94));
        rt_->DrawTextW(snip.c_str(), static_cast<UINT32>(snip.size()), tf_snippet_,
            D2D1::RectF(list_x + 21.0f, y + 42.0f, content_r - 10.0f, y + 59.0f), brush_);

        if (show_badge) {
            std::wstring b = Utf8ToW(EmailForAccountId(m.account_id).c_str());
            brush_->SetColor(Hex(p.accent, 0.8f));
            rt_->DrawTextW(b.c_str(), static_cast<UINT32>(b.size()), tf_caption_,
                D2D1::RectF(list_x + 21.0f, y + 54.0f, content_r - 10.0f, y + 66.0f), brush_);
        }

        brush_->SetColor(Hex(0xE8EEF5));
        rt_->FillRectangle(D2D1::RectF(list_x + 8.0f, y + kMsgRowH - 1.0f, content_r - 8.0f, y + kMsgRowH), brush_);
    }

    if (list_scroll_.max_pos > 1.0f) {
        D2D1_RECT_F sbr = D2D1::RectF(list_x + list_w - 14.0f, items_top, list_x + list_w, bot);
        DrawAeroScrollbar(rt_, brush_, sbr.left, sbr.top, 14.0f, bot - items_top,
            list_scroll_.pos, list_scroll_.max_pos, total_h, PtIn(sbr, mouse_x_, mouse_y_));
    }
    rt_->PopAxisAlignedClip();
}

void AeroApp::DrawReadingOrCompose(const AeroGlassPreset& p, float rx, float rw, float bot) {
    float top_h = TopTotalH();
    brush_->SetColor(Hex(0xFFFFFF));
    rt_->FillRectangle(D2D1::RectF(rx, top_h, rx + rw, bot), brush_);

    if (compose_open_) {
        // Glossy Vista/Win7 Compose Toolbar Strip
        D2D1_RECT_F cbar = D2D1::RectF(rx, top_h, rx + rw, top_h + 44.0f);
        DrawAeroGlossRect(rt_, brush_, cbar, 0.0f,
            Hex(0xFBFDFF), Hex(0xF1F7FD), Hex(0xE4EFFB), Hex(0xEFF6FD),
            D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.8f));
        brush_->SetColor(Hex(0xC9D9EB));
        rt_->FillRectangle(D2D1::RectF(rx, top_h + 43.0f, rx + rw, top_h + 44.0f), brush_);

        float bx = rx + 20.0f;
        float by = top_h + 7.0f;
        compose_send_rect_       = D2D1::RectF(bx, by, bx + 68.0f,  by + 30.0f); bx += 73.0f;
        compose_save_draft_rect_ = D2D1::RectF(bx, by, bx + 84.0f,  by + 30.0f); bx += 89.0f;
        compose_discard_rect_    = D2D1::RectF(bx, by, bx + 68.0f,  by + 30.0f); bx += 73.0f;
        compose_attach_rect_     = D2D1::RectF(bx, by, bx + 82.0f,  by + 30.0f); bx += 87.0f;
        compose_md_rect_         = D2D1::RectF(bx, by, bx + 106.0f, by + 30.0f); bx += 112.0f;
        compose_write_rect_      = D2D1::RectF(bx, by, bx + 54.0f,  by + 30.0f); bx += 59.0f;
        compose_preview_rect_    = D2D1::RectF(bx, by, bx + 66.0f,  by + 30.0f);

        auto draw_aero_btn = [&](const D2D1_RECT_F& r, const wchar_t* text, bool primary, bool active) {
            bool hov = PtIn(r, mouse_x_, mouse_y_);
            if (primary) {
                DrawAeroGlossRect(rt_, brush_, r, 3.0f,
                    hov ? Hex(0x69C2FF) : Hex(0x52B0F5),
                    hov ? Hex(0x3298E8) : Hex(0x2888D8),
                    hov ? Hex(0x1674C4) : Hex(0x1266B2),
                    hov ? Hex(0x288CE0) : Hex(0x1E7AC8),
                    Hex(0x0E4E8A), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f),
                    Hex(0x7CE2FF, hov ? 0.78f : 0.45f));
                brush_->SetColor(Hex(0xFFFFFF));
            } else {
                DrawAeroGlossRect(rt_, brush_, r, 3.0f,
                    active || hov ? Hex(0xEFF8FF) : Hex(0xFCFDFF),
                    active || hov ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
                    active || hov ? Hex(0xBBE2FB) : Hex(0xDDE5EF),
                    active || hov ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
                    active || hov ? Hex(0x3C7FB1) : Hex(0x9FB2C7),
                    D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                    (active || hov) ? Hex(0x98E0FF, hov ? 0.58f : 0.34f) : D2D1::ColorF(0, 0, 0, 0));
                brush_->SetColor(active ? Hex(p.accent_dark) : Hex(0x1C2B3B));
            }
            rt_->DrawTextW(text, static_cast<UINT32>(wcslen(text)), tf_center_, r, brush_);
        };

        std::wstring att_btn_lbl = compose_attachments_.empty()
            ? L"Attach"
            : (L"Attach (" + std::to_wstring(compose_attachments_.size()) + L")");
        draw_aero_btn(compose_send_rect_, sending_ ? L"Sending..." : L"Send", true, false);
        draw_aero_btn(compose_save_draft_rect_, L"Save Draft", false, !active_draft_id_.empty());
        draw_aero_btn(compose_discard_rect_, L"Discard", false, false);
        draw_aero_btn(compose_attach_rect_, att_btn_lbl.c_str(), false, !compose_attachments_.empty());
        draw_aero_btn(compose_md_rect_, compose_markdown_ ? L"Markdown: On" : L"Markdown: Off", false, compose_markdown_);
        draw_aero_btn(compose_write_rect_, L"Write", false, !compose_preview_);
        draw_aero_btn(compose_preview_rect_, L"Preview", false, compose_preview_);

        // Dedicated From Row right below toolbar (zero overlap!)
        brush_->SetColor(Hex(0x5A6E82));
        rt_->DrawTextW(L"From", 4, tf_sender_, D2D1::RectF(rx + 24.0f, top_h + 56.0f, rx + 72.0f, top_h + 78.0f), brush_);
        if (!accounts_.empty()) {
            compose_from_rect_ = D2D1::RectF(rx + 78.0f, top_h + 52.0f, rx + rw - 24.0f, top_h + 80.0f);
            if (PtIn(compose_from_rect_, mouse_x_, mouse_y_) && accounts_.size() > 1) {
                brush_->SetColor(Hex(0xEDF5FE));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(compose_from_rect_, 3.0f, 3.0f), brush_);
            }
            std::wstring fl = Utf8ToW(accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))].email.c_str());
            if (accounts_.size() > 1) fl += L"  (Click to switch)";
            brush_->SetColor(Hex(0x162433));
            rt_->DrawTextW(fl.c_str(), static_cast<UINT32>(fl.size()), tf_sender_,
                D2D1::RectF(compose_from_rect_.left + 2.0f, top_h + 56.0f, compose_from_rect_.right - 6.0f, top_h + 78.0f), brush_);
        }
        brush_->SetColor(Hex(0xDCE6F2));
        rt_->FillRectangle(D2D1::RectF(rx + 24.0f, top_h + 84.0f, rx + rw - 24.0f, top_h + 85.0f), brush_);

        brush_->SetColor(Hex(0x5A6E82));
        rt_->DrawTextW(L"To", 2, tf_sender_, D2D1::RectF(rx + 24.0f, top_h + 93.0f, rx + 72.0f, top_h + 115.0f), brush_);
        brush_->SetColor(Hex(0xDCE6F2));
        rt_->FillRectangle(D2D1::RectF(rx + 24.0f, top_h + 120.0f, rx + rw - 24.0f, top_h + 121.0f), brush_);
        rt_->FillRectangle(D2D1::RectF(rx + 24.0f, top_h + 158.0f, rx + rw - 24.0f, top_h + 159.0f), brush_);

        compose_att_rects_.clear();
        float comp_att_off = 0.0f;
        if (!compose_attachments_.empty()) {
            comp_att_off = 38.0f;
            float ax = rx + 24.0f;
            float ay = top_h + 165.0f;
            float max_ax = rx + rw - 24.0f;
            for (const auto& att : compose_attachments_) {
                std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.bytes.size()) + L")  \x00D7";
                float cw_chip = std::clamp(22.0f + static_cast<float>(chip_txt.size()) * 6.5f, 84.0f, 240.0f);
                if (ax + cw_chip > max_ax && ax > rx + 24.0f) break;
                D2D1_RECT_F cr = D2D1::RectF(ax, ay, std::min(ax + cw_chip, max_ax), ay + 25.0f);
                compose_att_rects_.push_back(cr);
                bool hov = PtIn(cr, mouse_x_, mouse_y_);
                DrawAeroGlossRect(rt_, brush_, cr, 3.0f,
                    hov ? Hex(0xFFEFF0) : Hex(0xF6FAFF), hov ? Hex(0xFDDCDF) : Hex(0xE8F3FE),
                    hov ? Hex(0xF9C6CB) : Hex(0xD8EAFC), hov ? Hex(0xFCD6DA) : Hex(0xE8F3FE),
                    hov ? Hex(0xC94D58) : Hex(0x8BB2DB), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f));
                brush_->SetColor(hov ? Hex(0x8C1D28) : Hex(0x1B314A));
                rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                    D2D1::RectF(cr.left + 8.0f, cr.top + 4.5f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
                ax = cr.right + 6.0f;
            }
            brush_->SetColor(Hex(0xDCE6F2));
            rt_->FillRectangle(D2D1::RectF(rx + 24.0f, top_h + 196.0f, rx + rw - 24.0f, top_h + 197.0f), brush_);
        }

        if (compose_preview_) {
            D2D1_RECT_F pbox = D2D1::RectF(rx + 24.0f, top_h + 168.0f + comp_att_off, rx + rw - 24.0f, bot - 14.0f);
            brush_->SetColor(Hex(0xFFFFFF));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(pbox, 3.0f, 3.0f), brush_);
            brush_->SetColor(Hex(0xC5D5E8));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(pbox, 3.0f, 3.0f), brush_, 1.0f);
            reading_scroll_.Clamp(std::max(0.0f, preview_canvas_.ContentHeight() - (pbox.bottom - pbox.top) + 32.0f));
            float sb_w = (reading_scroll_.max_pos > 1.0f) ? 14.0f : 0.0f;
            preview_canvas_.Draw(rt_, brush_, pbox.left + 14.0f, pbox.top + 10.0f,
                pbox.left + 2.0f, pbox.top + 2.0f, pbox.right - 2.0f - sb_w, pbox.bottom - 2.0f, reading_scroll_.pos, 1.0f);
            if (reading_scroll_.max_pos > 1.0f) {
                D2D1_RECT_F sbr = D2D1::RectF(pbox.right - 15.0f, pbox.top + 1.0f, pbox.right - 1.0f, pbox.bottom - 1.0f);
                DrawAeroScrollbar(rt_, brush_, sbr.left, sbr.top, 14.0f, sbr.bottom - sbr.top,
                    reading_scroll_.pos, reading_scroll_.max_pos, preview_canvas_.ContentHeight() + 32.0f, PtIn(sbr, mouse_x_, mouse_y_));
            }
        }
        return;
    }

    if (!has_active_msg_) {
        const wchar_t* h_txt = L"Select a message to read";
        const wchar_t* s_txt = L"Press Ctrl+N to compose, F5 to sync, or click Glass to change Aero tint";
        float mid_y = top_h + (bot - top_h) * 0.38f;
        brush_->SetColor(Hex(0x6A7E94));
        rt_->DrawTextW(h_txt, static_cast<UINT32>(wcslen(h_txt)), tf_reading_h_,
            D2D1::RectF(rx + 36.0f, mid_y, rx + rw - 36.0f, mid_y + 36.0f), brush_);
        brush_->SetColor(Hex(0x8899AB));
        rt_->DrawTextW(s_txt, static_cast<UINT32>(wcslen(s_txt)), tf_sender_,
            D2D1::RectF(rx + 36.0f, mid_y + 38.0f, rx + rw - 36.0f, mid_y + 62.0f), brush_);
        return;
    }

    float a = reading_fade_anim_.value;
    float y = top_h + 6.0f;
    float cx = rx + 10.0f;
    float cw = std::max(220.0f, rw - 20.0f);

    // Classic Vista / Windows 7 Soft Sky-Blue Glossy Header Card
    D2D1_RECT_F hdr = D2D1::RectF(cx, y, cx + cw, y + 88.0f);
    DrawAeroGlossRect(rt_, brush_, hdr, 4.0f,
        Hex(0xFAFCFF, a), Hex(0xF0F6FD, a), Hex(0xE6F0FB, a), Hex(0xEFF6FD, a),
        Hex(0xC2D4E8, a), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f * a));

    std::wstring subj = Utf8ToW(active_msg_.subject.c_str());
    brush_->SetColor(Hex(0x132233, a));
    rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), tf_reading_h_,
        D2D1::RectF(hdr.left + 16.0f, hdr.top + 8.0f, hdr.right - 16.0f, hdr.top + 40.0f), brush_);

    // Glossy Frutiger Aero Sender Orb Badge (mathematically dead-center initial!)
    float badge_cx = hdr.left + 32.0f;
    float badge_cy = hdr.top + 61.0f;
    DrawAeroOrb(rt_, brush_, badge_cx, badge_cy, 16.0f, 0x5CC8FF, p.accent_dark, a);
    std::wstring init = InitialsFor(active_msg_.from_name.empty() ? active_msg_.from_email : active_msg_.from_name);
    brush_->SetColor(Hex(0xFFFFFF, a));
    rt_->DrawTextW(init.c_str(), static_cast<UINT32>(init.size()), tf_avatar_,
        D2D1::RectF(badge_cx - 16.0f, badge_cy - 16.0f, badge_cx + 16.0f, badge_cy + 16.0f), brush_);

    std::wstring fname = Utf8ToW(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    std::wstring fmail = Utf8ToW(active_msg_.from_email.c_str());
    std::wstring fdate = FormatDateFull(active_msg_.date_ms);

    brush_->SetColor(Hex(0x162433, a));
    rt_->DrawTextW(fname.c_str(), static_cast<UINT32>(fname.size()), tf_sender_b_,
        D2D1::RectF(hdr.left + 58.0f, hdr.top + 45.0f, hdr.right - 140.0f, hdr.top + 64.0f), brush_);
    brush_->SetColor(Hex(0x52677D, a));
    rt_->DrawTextW(fmail.c_str(), static_cast<UINT32>(fmail.size()), tf_caption_,
        D2D1::RectF(hdr.left + 58.0f, hdr.top + 63.0f, hdr.right - 140.0f, hdr.top + 80.0f), brush_);
    brush_->SetColor(Hex(0x5C7187, a));
    rt_->DrawTextW(fdate.c_str(), static_cast<UINT32>(fdate.size()), tf_caption_,
        D2D1::RectF(hdr.right - 134.0f, hdr.top + 48.0f, hdr.right - 14.0f, hdr.top + 66.0f), brush_);

    y = hdr.bottom + 8.0f;

    // Glossy Aero Attachment Chips Strip (click to download & save)
    read_att_rects_.clear();
    if (!active_attachments_.empty()) {
        float ax = cx;
        float max_ax = cx + cw;
        for (const auto& att : active_attachments_) {
            std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.size_bytes) + L")";
            float cw_chip = std::clamp(22.0f + static_cast<float>(chip_txt.size()) * 6.5f, 92.0f, 250.0f);
            if (ax + cw_chip > max_ax && ax > cx) break;
            D2D1_RECT_F cr = D2D1::RectF(ax, y, std::min(ax + cw_chip, max_ax), y + 26.0f);
            read_att_rects_.push_back({ att, cr });
            bool hov = PtIn(cr, mouse_x_, mouse_y_);
            DrawAeroGlossRect(rt_, brush_, cr, 3.0f,
                hov ? Hex(0xEEF7FF, a) : Hex(0xFAFCFF, a),
                hov ? Hex(0xD8ECFD, a) : Hex(0xEFF5FC, a),
                hov ? Hex(0xBCE0FB, a) : Hex(0xE1ECF8, a),
                hov ? Hex(0xD2EAFC, a) : Hex(0xEDF4FC, a),
                hov ? Hex(0x3C7FB1, a) : Hex(0xAFC5DD, a),
                D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f * a),
                hov ? Hex(0x98E0FF, 0.45f * a) : D2D1::ColorF(0, 0, 0, 0));
            brush_->SetColor(hov ? Hex(p.accent_dark, a) : Hex(0x1C3147, a));
            rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                D2D1::RectF(cr.left + 8.0f, cr.top + 5.0f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
            ax = cr.right + 6.0f;
        }
        y += 36.0f;
    }

    // Smoothly expanding Glossy Inline Reply Card above original email
    if (inline_reply_anim_.value > 0.01f) {
        float rh = 136.0f * inline_reply_anim_.value;
        D2D1_RECT_F card = D2D1::RectF(cx, y, cx + cw, y + rh);
        DrawAeroGlossRect(rt_, brush_, card, 4.0f,
            Hex(0xF8FBFF), Hex(0xEDF5FE), Hex(0xE4EFFB), Hex(0xEEF6FD),
            Hex(0x5A91C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f));
        if (inline_reply_anim_.value > 0.55f) {
            std::wstring rl = L"Replying to " + fname + L" (Markdown enabled, Ctrl+Enter to send)";
            brush_->SetColor(Hex(0x1B2B3B));
            rt_->DrawTextW(rl.c_str(), static_cast<UINT32>(rl.size()), tf_caption_,
                D2D1::RectF(card.left + 12.0f, card.top + 8.0f, card.right - 170.0f, card.top + 26.0f), brush_);

            inline_send_rect_    = D2D1::RectF(card.right - 158.0f, card.top + 5.0f, card.right - 88.0f, card.top + 30.0f);
            inline_discard_rect_ = D2D1::RectF(card.right - 82.0f,  card.top + 5.0f, card.right - 10.0f, card.top + 30.0f);

            bool hs = PtIn(inline_send_rect_, mouse_x_, mouse_y_);
            bool hd = PtIn(inline_discard_rect_, mouse_x_, mouse_y_);
            DrawAeroGlossRect(rt_, brush_, inline_send_rect_, 3.0f,
                hs ? Hex(0x69C2FF) : Hex(0x52B0F5), hs ? Hex(0x3298E8) : Hex(0x2888D8),
                hs ? Hex(0x1674C4) : Hex(0x1266B2), hs ? Hex(0x288CE0) : Hex(0x1E7AC8),
                Hex(0x0E4E8A), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.5f),
                Hex(0x7CE2FF, hs ? 0.78f : 0.45f));
            brush_->SetColor(Hex(0xFFFFFF));
            rt_->DrawTextW(L"Send", 4, tf_center_, inline_send_rect_, brush_);

            DrawAeroGlossRect(rt_, brush_, inline_discard_rect_, 3.0f,
                hd ? Hex(0xEFF8FF) : Hex(0xFCFDFF), hd ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
                hd ? Hex(0xBBE2FB) : Hex(0xDDE5EF), hd ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
                hd ? Hex(0x3C7FB1) : Hex(0x9FB2C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                hd ? Hex(0x98E0FF, 0.52f) : D2D1::ColorF(0, 0, 0, 0));
            brush_->SetColor(Hex(0x1C2B3B));
            rt_->DrawTextW(L"Discard", 7, tf_center_, inline_discard_rect_, brush_);
        }
        y += rh + 10.0f;
    }

    // Direct2D litehtml reading body
    html_area_rect_ = D2D1::RectF(cx, y, cx + cw, bot - 12.0f);
    brush_->SetColor(Hex(0xFFFFFF));
    rt_->FillRoundedRectangle(D2D1::RoundedRect(html_area_rect_, 3.0f, 3.0f), brush_);
    brush_->SetColor(Hex(0xD2DFEE));
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(html_area_rect_, 3.0f, 3.0f), brush_, 1.0f);

    reading_scroll_.Clamp(std::max(0.0f, html_canvas_.ContentHeight() - (html_area_rect_.bottom - html_area_rect_.top) + 28.0f));
    float sb_w = (reading_scroll_.max_pos > 1.0f) ? 14.0f : 0.0f;

    html_canvas_.Draw(rt_, brush_,
        html_area_rect_.left + 14.0f, html_area_rect_.top + 12.0f,
        html_area_rect_.left + 1.0f,  html_area_rect_.top + 1.0f,
        html_area_rect_.right - 1.0f - sb_w, html_area_rect_.bottom - 1.0f,
        reading_scroll_.pos, a);

    if (reading_scroll_.max_pos > 1.0f) {
        D2D1_RECT_F sbr = D2D1::RectF(html_area_rect_.right - 15.0f, html_area_rect_.top + 1.0f,
                                      html_area_rect_.right - 1.0f, html_area_rect_.bottom - 1.0f);
        DrawAeroScrollbar(rt_, brush_, sbr.left, sbr.top, 14.0f, sbr.bottom - sbr.top,
            reading_scroll_.pos, reading_scroll_.max_pos, html_canvas_.ContentHeight() + 28.0f, PtIn(sbr, mouse_x_, mouse_y_));
    }
}

void AeroApp::DrawStatusBar(const AeroGlassPreset& p, float fx, float fw, float bot) {
    D2D1_RECT_F sb = D2D1::RectF(fx, bot, fx + fw, bot + kStatusBarH);
    DrawAeroGlossRect(rt_, brush_, sb, 0.0f,
        Hex(0xF8FBFF), Hex(0xEFF4FA), Hex(0xE4ECF5), Hex(0xEDF3FA),
        D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.8f));
    brush_->SetColor(Hex(0xC5D5E8));
    rt_->FillRectangle(D2D1::RectF(fx, bot, fx + fw, bot + 1.0f), brush_);

    std::wstring left = status_text_ + L"   |   " + active_nav_.label + L" (" + std::to_wstring(messages_.size()) + L")";
    brush_->SetColor(Hex(0x3E5266));
    rt_->DrawTextW(left.c_str(), static_cast<UINT32>(left.size()), tf_caption_,
        D2D1::RectF(fx + 8.0f, bot + 4.0f, fx + fw - 330.0f, bot + kStatusBarH), brush_);

    const wchar_t* mode_lbl = L"Layered Aero";
    if (glass_backend_ == GlassBackend::NativeWin7Frame) {
        BOOL dwm_on = FALSE;
        DwmIsCompositionEnabled(&dwm_on);
        mode_lbl = dwm_on ? L"Native Win7 Aero" : L"Native Win7 Basic";
    } else if (glass_backend_ == GlassBackend::PureDwmBlurBehind) {
        mode_lbl = blur_mode_ == GlassBlurMode::SystemBlur ? L"System Blur"
                 : blur_mode_ == GlassBlurMode::Clear      ? L"Clear Glass" : L"Opaque Glass";
    }
    std::wstring right = std::wstring(p.name) + L" (" + mode_lbl + L")   |   " + std::to_wstring(accounts_.size())
                       + (accounts_.size() == 1 ? L" Account" : L" Accounts");
    rt_->DrawTextW(right.c_str(), static_cast<UINT32>(right.size()), tf_caption_,
        D2D1::RectF(fx + fw - 325.0f, bot + 4.0f, fx + fw - 8.0f, bot + kStatusBarH), brush_);
}

void AeroApp::DrawAccountsOverlay(const AeroGlassPreset& p, float W, float H) {
    float t = overlay_anim_.value;
    float fx = FrameInset();
    float gbar = GlassBarH();
    float top_h = TopTotalH();
    float inner_r = W - fx;
    float inner_b = H - fx;
    brush_->SetColor(D2D1::ColorF(0.06f, 0.12f, 0.20f, 0.28f * t));
    rt_->FillRectangle(D2D1::RectF(fx, gbar, inner_r, inner_b), brush_);

    float ox = inner_r - kOverlayW * t;
    D2D1_RECT_F panel = D2D1::RectF(ox, gbar, ox + kOverlayW, inner_b);
    brush_->SetColor(Hex(0xF7FAFE));
    rt_->FillRectangle(panel, brush_);
    brush_->SetColor(Hex(p.glass_border));
    rt_->FillRectangle(D2D1::RectF(ox, gbar, ox + 1.5f, inner_b), brush_);

    // Glossy Aero Panel Header
    D2D1_RECT_F hdr = D2D1::RectF(ox + 1.5f, gbar, ox + kOverlayW, top_h);
    DrawAeroGlossRect(rt_, brush_, hdr, 0.0f,
        Hex(p.cmd_top_hi), Hex(p.cmd_top_lo), Hex(p.cmd_bot_hi), Hex(p.cmd_bot_lo),
        D2D1::ColorF(0, 0, 0, 0), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.75f));
    brush_->SetColor(Hex(0xB9CBE0));
    rt_->FillRectangle(D2D1::RectF(ox, top_h - 1.0f, ox + kOverlayW, top_h), brush_);

    brush_->SetColor(Hex(0x162433));
    rt_->DrawTextW(L"Accounts & Aero Glass", 21, tf_sender_b_, D2D1::RectF(ox + 20.0f, gbar + 13.0f, ox + kOverlayW - 76.0f, top_h), brush_);

    overlay_close_rect_ = D2D1::RectF(ox + kOverlayW - 72.0f, gbar + 8.0f, ox + kOverlayW - 14.0f, gbar + 34.0f);
    DrawAeroGlossRect(rt_, brush_, overlay_close_rect_, 3.0f,
        Hex(0xFCFDFF), Hex(0xEFF3F8), Hex(0xDDE5EF), Hex(0xEAEFF6), Hex(0x9FB2C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f));
    brush_->SetColor(Hex(0x1C2B3B));
    rt_->DrawTextW(L"Close", 5, tf_center_, overlay_close_rect_, brush_);

    float y = top_h + 16.0f;

    // 1. 4 Glossy Aero Glass Tint Presets
    brush_->SetColor(Hex(0x2B4259));
    rt_->DrawTextW(L"Aero Glass Tint", 15, tf_sender_b_, D2D1::RectF(ox + 22.0f, y, ox + kOverlayW - 22.0f, y + 20.0f), brush_);
    y += 26.0f;

    for (int i = 0; i < kGlassPresetCount; ++i) {
        float gx = ox + 22.0f + static_cast<float>(i) * 80.0f;
        overlay_glass_rects_[i] = D2D1::RectF(gx, y, gx + 72.0f, y + 40.0f);
        DrawAeroGlossRect(rt_, brush_, overlay_glass_rects_[i], 4.0f,
            Hex(kGlassPresets[i].glass_tint), Hex(kGlassPresets[i].glass_tint),
            Hex(kGlassPresets[i].glass_deep), Hex(kGlassPresets[i].glass_tint),
            i == glass_idx_ ? Hex(0x124B85) : Hex(kGlassPresets[i].glass_border),
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.72f));
        if (i == glass_idx_) {
            DrawAeroIcon(d2d_factory_, rt_, brush_, AeroIconKind::Check, gx + 36.0f, y + 20.0f, 16.0f,
                kGlassPresets[i].dark_glass ? Hex(0xFFFFFF) : Hex(0x0E3A66), Hex(0xFFFFFF));
        }
    }
    y += 58.0f;

    // 1b. Glass backdrop mode (Win10/11 self-drawn frame only)
    if (UseCustomTitleBar()) {
        const wchar_t* blabels[kGlassBlurModeCount] = { L"System Blur", L"Clear", L"Opaque" };
        float bw = (kOverlayW - 44.0f - 12.0f) / 3.0f;
        for (int i = 0; i < kGlassBlurModeCount; ++i) {
            float bx = ox + 22.0f + static_cast<float>(i) * (bw + 6.0f);
            overlay_blur_rects_[i] = D2D1::RectF(bx, y - 10.0f, bx + bw, y + 18.0f);
            bool act = (static_cast<int>(blur_mode_) == i);
            bool hv = PtIn(overlay_blur_rects_[i], mouse_x_, mouse_y_);
            DrawAeroGlossRect(rt_, brush_, overlay_blur_rects_[i], 3.0f,
                act || hv ? Hex(0xEFF8FF) : Hex(0xFCFDFF),
                act || hv ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
                act || hv ? Hex(0xBBE2FB) : Hex(0xDDE5EF),
                act || hv ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
                act ? Hex(0x3C7FB1) : (hv ? Hex(0x7AA4D2) : Hex(0x9FB2C7)),
                D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
                act || hv ? Hex(0x98E0FF, act ? 0.50f : 0.32f) : D2D1::ColorF(0, 0, 0, 0));
            brush_->SetColor(act ? Hex(p.accent_dark) : Hex(0x1C2B3B));
            rt_->DrawTextW(blabels[i], static_cast<UINT32>(wcslen(blabels[i])), tf_center_, overlay_blur_rects_[i], brush_);
        }
        y += 40.0f;
    }

    // 2. Shared Multi-Account Manager + Configurable Auto-Refresh Cycle Pill + Export QR
    brush_->SetColor(Hex(0x2B4259));
    rt_->DrawTextW(L"Connected Accounts", 18, tf_sender_b_, D2D1::RectF(ox + 22.0f, y, ox + 164.0f, y + 22.0f), brush_);

    overlay_refresh_rect_ = D2D1::RectF(ox + 166.0f, y - 3.0f, ox + kOverlayW - 104.0f, y + 21.0f);
    {
        bool hrf = PtIn(overlay_refresh_rect_, mouse_x_, mouse_y_);
        DrawAeroGlossRect(rt_, brush_, overlay_refresh_rect_, 3.0f,
            hrf ? Hex(0xEFF8FF) : Hex(0xFCFDFF), hrf ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
            hrf ? Hex(0xBBE2FB) : Hex(0xDDE5EF), hrf ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
            hrf ? Hex(0x3C7FB1) : Hex(0x9FB2C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
            hrf ? Hex(0x98E0FF, 0.45f) : D2D1::ColorF(0, 0, 0, 0));
        std::wstring rf_lbl = L"Refresh: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(auto_refresh_minutes_);
        brush_->SetColor(Hex(0x1C2B3B));
        rt_->DrawTextW(rf_lbl.c_str(), static_cast<UINT32>(rf_lbl.size()), tf_center_, overlay_refresh_rect_, brush_);
    }

    overlay_qr_rect_ = D2D1::RectF(ox + kOverlayW - 98.0f, y - 3.0f, ox + kOverlayW - 22.0f, y + 21.0f);
    {
        bool hqr = PtIn(overlay_qr_rect_, mouse_x_, mouse_y_);
        DrawAeroGlossRect(rt_, brush_, overlay_qr_rect_, 3.0f,
            hqr ? Hex(0xEFF8FF) : Hex(0xFCFDFF), hqr ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
            hqr ? Hex(0xBBE2FB) : Hex(0xDDE5EF), hqr ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
            hqr ? Hex(0x3C7FB1) : Hex(0x9FB2C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
            hqr ? Hex(0x98E0FF, 0.45f) : D2D1::ColorF(0, 0, 0, 0));
        brush_->SetColor(Hex(0x0E3A66));
        rt_->DrawTextW(L"Export QR", 9, tf_center_, overlay_qr_rect_, brush_);
    }
    y += 26.0f;

    overlay_add_toggle_rect_ = D2D1::RectF(ox + 22.0f, y, ox + 156.0f, y + 30.0f);
    bool ha = PtIn(overlay_add_toggle_rect_, mouse_x_, mouse_y_);
    DrawAeroGlossRect(rt_, brush_, overlay_add_toggle_rect_, 3.0f,
        ha ? Hex(0x69C2FF) : Hex(0x52B0F5), ha ? Hex(0x3298E8) : Hex(0x2888D8),
        ha ? Hex(0x1674C4) : Hex(0x1266B2), ha ? Hex(0x288CE0) : Hex(0x1E7AC8),
        Hex(0x0E4E8A), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.5f),
        Hex(0x7CE2FF, ha ? 0.78f : 0.45f));
    brush_->SetColor(Hex(0xFFFFFF));
    const wchar_t* atxt = overlay_add_mode_ ? L"Back to List" : L"+ Add Account";
    rt_->DrawTextW(atxt, static_cast<UINT32>(wcslen(atxt)), tf_center_, overlay_add_toggle_rect_, brush_);

    overlay_ms_oauth_rect_ = D2D1::RectF(ox + 164.0f, y, ox + kOverlayW - 22.0f, y + 30.0f);
    {
        bool hms = PtIn(overlay_ms_oauth_rect_, mouse_x_, mouse_y_);
        DrawAeroGlossRect(rt_, brush_, overlay_ms_oauth_rect_, 3.0f,
            hms ? Hex(0x70D290) : Hex(0x52BE78), hms ? Hex(0x2EA65C) : Hex(0x249450),
            hms ? Hex(0x168040) : Hex(0x127038), hms ? Hex(0x289854) : Hex(0x1E8448),
            Hex(0x0E522A), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.5f),
            Hex(0x98FFBA, hms ? 0.75f : 0.42f));
        brush_->SetColor(Hex(0xFFFFFF));
        const wchar_t* mstxt = oauth_in_progress_ ? L"Waiting..." : L"Sign in with Outlook";
        rt_->DrawTextW(mstxt, static_cast<UINT32>(wcslen(mstxt)), tf_center_, overlay_ms_oauth_rect_, brush_);
    }
    y += 42.0f;

    overlay_remove_rects_.clear();
    if (!overlay_add_mode_) {
        for (const auto& acc : accounts_) {
            D2D1_RECT_F card = D2D1::RectF(ox + 22.0f, y, ox + kOverlayW - 22.0f, y + 48.0f);
            DrawAeroGlossRect(rt_, brush_, card, 3.0f,
                Hex(0xFFFFFF), Hex(0xF8FBFF), Hex(0xEFF5FC), Hex(0xF6FAFE), Hex(0xC5D6E8), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.8f));
            std::wstring em = Utf8ToW(acc.email.c_str());
            std::string host_meta = acc.imap_host;
            if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) host_meta += "  (OAuth 2.0)";
            std::wstring hs = Utf8ToW(host_meta.c_str());
            brush_->SetColor(Hex(0x162433));
            rt_->DrawTextW(em.c_str(), static_cast<UINT32>(em.size()), tf_sender_,
                D2D1::RectF(card.left + 10.0f, card.top + 6.0f, card.right - 74.0f, card.top + 25.0f), brush_);
            brush_->SetColor(Hex(0x63778C));
            rt_->DrawTextW(hs.c_str(), static_cast<UINT32>(hs.size()), tf_caption_,
                D2D1::RectF(card.left + 10.0f, card.top + 26.0f, card.right - 74.0f, card.top + 43.0f), brush_);

            D2D1_RECT_F rem = D2D1::RectF(card.right - 68.0f, card.top + 10.0f, card.right - 8.0f, card.top + 38.0f);
            overlay_remove_rects_.push_back({ acc.account_id, rem });
            bool hr = PtIn(rem, mouse_x_, mouse_y_);
            DrawAeroGlossRect(rt_, brush_, rem, 3.0f,
                hr ? Hex(0xFF9F91) : Hex(0xFCFDFF), hr ? Hex(0xF55040) : Hex(0xEFF3F8),
                hr ? Hex(0xD81E0E) : Hex(0xDDE5EF), hr ? Hex(0xF04434) : Hex(0xEAEFF6),
                hr ? Hex(0x8A180F) : Hex(0x9FB2C7), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.7f),
                hr ? Hex(0xFFAE78, 0.78f) : D2D1::ColorF(0, 0, 0, 0));
            brush_->SetColor(hr ? Hex(0xFFFFFF) : Hex(0x1C2B3B));
            rt_->DrawTextW(L"Remove", 6, tf_center_, rem, brush_);
            y += 56.0f;
        }
    } else {
        float oy = OverlayFieldsTop();
        const wchar_t* labels[4] = { L"Email", L"Password / App Password", L"IMAP Host (Port 993)", L"SMTP Host (Port 465)" };
        for (int i = 0; i < 4; ++i) {
            float ly = oy + static_cast<float>(i) * 50.0f;
            brush_->SetColor(Hex(0x3D5369));
            rt_->DrawTextW(labels[i], static_cast<UINT32>(wcslen(labels[i])), tf_caption_,
                D2D1::RectF(ox + 22.0f, ly, ox + kOverlayW - 22.0f, ly + 17.0f), brush_);
            D2D1_RECT_F box = D2D1::RectF(ox + 22.0f, ly + 18.0f, ox + kOverlayW - 22.0f, ly + 44.0f);
            brush_->SetColor(Hex(0xFFFFFF));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(box, 2.0f, 2.0f), brush_);
            brush_->SetColor(Hex(0xABBFD6));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(box, 2.0f, 2.0f), brush_, 1.1f);
        }

        float py = oy + 208.0f;
        overlay_proxy_rect_ = D2D1::RectF(ox + 22.0f, py, ox + kOverlayW - 22.0f, py + 24.0f);
        brush_->SetColor(Hex(0xFFFFFF));
        rt_->FillRectangle(D2D1::RectF(ox + 22.0f, py + 4.0f, ox + 38.0f, py + 20.0f), brush_);
        brush_->SetColor(Hex(0x5C85B2));
        rt_->DrawRectangle(D2D1::RectF(ox + 22.0f, py + 4.0f, ox + 38.0f, py + 20.0f), brush_, 1.2f);
        if (overlay_direct_proxy_) {
            DrawAeroIcon(d2d_factory_, rt_, brush_, AeroIconKind::Check, ox + 30.0f, py + 12.0f, 11.0f, Hex(p.accent_dark), Hex(0xFFFFFF));
        }
        brush_->SetColor(Hex(0x1C2B3B));
        rt_->DrawTextW(L"Bypass system proxy (Direct)", 28, tf_caption_,
            D2D1::RectF(ox + 46.0f, py + 4.0f, ox + kOverlayW - 22.0f, py + 22.0f), brush_);

        overlay_save_rect_ = D2D1::RectF(ox + 22.0f, py + 34.0f, ox + 174.0f, py + 66.0f);
        bool hsv = PtIn(overlay_save_rect_, mouse_x_, mouse_y_);
        DrawAeroGlossRect(rt_, brush_, overlay_save_rect_, 3.0f,
            hsv ? Hex(0x69C2FF) : Hex(0x52B0F5), hsv ? Hex(0x3298E8) : Hex(0x2888D8),
            hsv ? Hex(0x1674C4) : Hex(0x1266B2), hsv ? Hex(0x288CE0) : Hex(0x1E7AC8),
            Hex(0x0E4E8A), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.5f),
            Hex(0x7CE2FF, hsv ? 0.78f : 0.45f));
        brush_->SetColor(Hex(0xFFFFFF));
        rt_->DrawTextW(L"Save & Connect", 14, tf_center_, overlay_save_rect_, brush_);
    }

    // 3. Interface Era Switcher pinned cleanly at drawer bottom (2 compact rows: 4 + 3)
    float ey = inner_b - 96.0f;
    brush_->SetColor(Hex(0xC5D5E8));
    rt_->FillRectangle(D2D1::RectF(ox + 16.0f, ey - 8.0f, ox + kOverlayW - 16.0f, ey - 7.0f), brush_);
    brush_->SetColor(Hex(0x2B4259));
    rt_->DrawTextW(L"Interface Era (Via Launcher & Exit)", 35, tf_caption_,
        D2D1::RectF(ox + 22.0f, ey - 2.0f, ox + kOverlayW - 22.0f, ey + 15.0f), brush_);
    auto saved_era = BurnMail::Windows::LoadPreferredEra();
    float usable_w = kOverlayW - 44.0f;
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        auto era = static_cast<BurnMail::Windows::UiEra>(i);
        int row = (i < 4) ? 0 : 1;
        int col = (i < 4) ? i : (i - 4);
        int cols = (row == 0) ? 4 : 3;
        float ew = (usable_w - static_cast<float>(cols - 1) * 4.0f) / static_cast<float>(cols);
        float ex = ox + 22.0f + static_cast<float>(col) * (ew + 4.0f);
        float ry = ey + 18.0f + static_cast<float>(row) * 30.0f;
        overlay_era_rects_[i] = D2D1::RectF(ex, ry, ex + ew, ry + 26.0f);
        bool act = (saved_era == era);
        bool hv  = PtIn(overlay_era_rects_[i], mouse_x_, mouse_y_);
        DrawAeroGlossRect(rt_, brush_, overlay_era_rects_[i], 3.0f,
            act || hv ? Hex(0xEFF8FF) : Hex(0xFCFDFF),
            act || hv ? Hex(0xD9EEFC) : Hex(0xEFF3F8),
            act || hv ? Hex(0xBBE2FB) : Hex(0xDDE5EF),
            act || hv ? Hex(0xD0ECFC) : Hex(0xEAEFF6),
            act ? Hex(0x3C7FB1) : (hv ? Hex(0x7AA4D2) : Hex(0x9FB2C7)),
            D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f),
            act || hv ? Hex(0x98E0FF, act ? 0.52f : 0.32f) : D2D1::ColorF(0, 0, 0, 0));
        brush_->SetColor(act ? Hex(p.accent_dark) : Hex(0x1C2B3B));
        const wchar_t* lbl = BurnMail::Windows::UiEraShortName(era);
        rt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), tf_center_, overlay_era_rects_[i], brush_);
    }
}

void AeroApp::DrawAeroToast(const AeroGlassPreset& p, float W) {
    float t = toast_anim_.value;
    float tw = 320.0f, th = 62.0f;
    float tx = W - (tw + 14.0f) * t;
    float ty = TopTotalH() + 12.0f;
    DrawAeroGlossRect(rt_, brush_, D2D1::RectF(tx, ty, tx + tw, ty + th), 4.0f,
        Hex(0xFFFFFF, 0.96f), Hex(0xF1F7FE, 0.96f), Hex(0xE1EEFC, 0.96f), Hex(0xEDF5FE, 0.96f),
        Hex(p.glass_border, 0.95f), D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.9f));
    DrawAeroOrb(rt_, brush_, tx + 22.0f, ty + th * 0.5f, 8.0f, 0x5CC8FF, p.accent_dark, 1.0f);
    brush_->SetColor(Hex(0x142436));
    rt_->DrawTextW(toast_title_.c_str(), static_cast<UINT32>(toast_title_.size()), tf_sender_b_,
        D2D1::RectF(tx + 40.0f, ty + 10.0f, tx + tw - 12.0f, ty + 30.0f), brush_);
    brush_->SetColor(Hex(0x4E647A));
    rt_->DrawTextW(toast_body_.c_str(), static_cast<UINT32>(toast_body_.size()), tf_caption_,
        D2D1::RectF(tx + 40.0f, ty + 32.0f, tx + tw - 12.0f, ty + th - 8.0f), brush_);
}

void AeroApp::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;

    if (drag_nav_split_) {
        nav_width_ = std::clamp(drag_start_w_ + (x - drag_start_x_), 170.0f, std::min(400.0f, client_w_ - list_width_ - 320.0f));
        LayoutNativeControls();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (drag_list_split_) {
        list_width_ = std::clamp(drag_start_w_ + (x - drag_start_x_), 240.0f, std::min(560.0f, client_w_ - nav_width_ - 320.0f));
        LayoutNativeControls();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (html_selecting_) {
        if (!html_dragged_ && (std::fabs(x - html_sel_down_x_) > 3.0f || std::fabs(y - html_sel_down_y_) > 3.0f)) {
            html_dragged_ = true;
        }
        if (html_dragged_) {
            float lx = x - (html_area_rect_.left + 14.0f);
            float ly = y - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
            html_canvas_.SelectRange(html_sel_anchor_x_, html_sel_anchor_y_, lx, ly);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }

    int new_cap = -1;
    for (int i = 0; i < 3; ++i) if (PtIn(cap_rects_[i], x, y)) { new_cap = i; break; }

    int new_cmd = 0;
    if (!overlay_open_) {
        for (const auto& b : cmd_buttons_) if (PtIn(b.rect, x, y)) { new_cmd = b.id; break; }
    }

    float fx = FrameInset();
    float top_h = TopTotalH();
    float bot = client_h_ - fx - kStatusBarH;
    int new_nav = -1;
    if (!overlay_open_ && x >= fx && x < fx + nav_width_ && y >= top_h && y < bot) {
        for (size_t i = 0; i < nav_items_.size(); ++i) {
            if (PtIn(nav_items_[i].rect, x, y)) { new_nav = static_cast<int>(i); break; }
        }
    }

    int new_msg = -1;
    float items_top = top_h + kListHdrH + (syncing_ ? 29.0f : 0.0f);
    if (!overlay_open_ && x > fx + nav_width_ && x <= fx + nav_width_ + list_width_ && y >= items_top && y < bot) {
        int idx = static_cast<int>((y - items_top + list_scroll_.pos) / kMsgRowH);
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) new_msg = idx;
    }

    bool near_sb = (std::fabs(x - (fx + nav_width_)) <= 18.0f)
                || (std::fabs(x - (fx + nav_width_ + list_width_)) <= 18.0f)
                || (x >= client_w_ - fx - 38.0f);
    bool near_filter = (y >= top_h && y <= top_h + kListHdrH + 2.0f && x >= fx + nav_width_ && x <= fx + nav_width_ + list_width_);
    bool glow_changed = (hover_cap_ != new_cap) || (hover_cmd_id_ != new_cmd);
    bool other_changed = (hover_nav_idx_ != new_nav) || (hover_msg_idx_ != new_msg)
                      || overlay_open_ || compose_open_ || inline_reply_open_ || !active_attachments_.empty() || near_sb || near_filter;

    hover_cap_ = new_cap;
    hover_cmd_id_ = new_cmd;
    hover_nav_idx_ = new_nav;
    hover_msg_idx_ = new_msg;

    if (glow_changed) EnsureAnimLoop();
    else if (other_changed && !anim_active_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void AeroApp::OnLButtonDown(float x, float y) {
    SetFocus(hwnd_);
    float fx = FrameInset();
    float top_h = TopTotalH();
    float bot = client_h_ - fx - kStatusBarH;
    if (!overlay_open_ && y >= top_h && y < bot) {
        if (std::fabs(x - (fx + nav_width_)) <= 5.0f) {
            drag_nav_split_ = true; drag_start_x_ = x; drag_start_w_ = nav_width_; SetCapture(hwnd_); return;
        }
        if (std::fabs(x - (fx + nav_width_ + list_width_)) <= 5.0f) {
            drag_list_split_ = true; drag_start_x_ = x; drag_start_w_ = list_width_; SetCapture(hwnd_); return;
        }
        if (!compose_open_ && has_active_msg_ && html_canvas_.HasDocument() && PtIn(html_area_rect_, x, y)) {
            html_selecting_ = true;
            html_dragged_ = false;
            html_sel_down_x_ = x;
            html_sel_down_y_ = y;
            html_sel_anchor_x_ = x - (html_area_rect_.left + 14.0f);
            html_sel_anchor_y_ = y - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
            if (html_canvas_.HasSelection()) {
                html_canvas_.ClearSelection();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            SetCapture(hwnd_);
            return;
        }
    }
    if (hover_cmd_id_ != 0) {
        pressed_cmd_id_ = hover_cmd_id_;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void AeroApp::OnLButtonUp(float x, float y) {
    if (html_selecting_) {
        bool was_dragged = html_dragged_;
        html_selecting_ = false;
        html_dragged_ = false;
        ReleaseCapture();
        if (!was_dragged && has_active_msg_ && PtIn(html_area_rect_, x, y)) {
            float lx = x - (html_area_rect_.left + 14.0f);
            float ly = y - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
            std::string url = html_canvas_.HitTestLink(lx, ly);
            if (!url.empty()) {
                std::wstring wurl = Utf8ToW(url.c_str());
                ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                ShowToast(L"Opened Link", wurl);
            }
        }
        return;
    }
    if (drag_nav_split_ || drag_list_split_) {
        drag_nav_split_ = drag_list_split_ = false;
        ReleaseCapture();
        SaveSettingsToRegistry();
        float rw = std::max(260.0f, client_w_ - nav_width_ - list_width_ - 64.0f);
        if (html_canvas_.HasDocument()) html_canvas_.Layout(rw);
        if (compose_open_ && compose_preview_ && preview_canvas_.HasDocument()) preview_canvas_.Layout(rw);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    pressed_cmd_id_ = 0;

    // Caption buttons (only active when using custom titlebar on Win10/11)
    if (UseCustomTitleBar()) {
        if (PtIn(cap_rects_[0], x, y)) { ShowWindow(hwnd_, SW_MINIMIZE); return; }
        if (PtIn(cap_rects_[1], x, y)) { ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE); return; }
        if (PtIn(cap_rects_[2], x, y)) { PostMessageW(hwnd_, WM_CLOSE, 0, 0); return; }
    }

    // Accounts & Glass Overlay
    if (overlay_open_) {
        if (x < client_w_ - kOverlayW || PtIn(overlay_close_rect_, x, y)) {
            SetOverlayOpen(false);
            return;
        }
        for (int i = 0; i < kGlassPresetCount; ++i) {
            if (PtIn(overlay_glass_rects_[i], x, y)) {
                glass_idx_ = i;
                ApplyDwmBackdropForCurrentPreset();
                SaveSettingsToRegistry();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
        if (UseCustomTitleBar()) {
            for (int i = 0; i < kGlassBlurModeCount; ++i) {
                if (PtIn(overlay_blur_rects_[i], x, y)) {
                    blur_mode_ = static_cast<GlassBlurMode>(i);
                    ApplyDwmBackdropForCurrentPreset();
                    SaveSettingsToRegistry();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return;
                }
            }
        }
        for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
            if (PtIn(overlay_era_rects_[i], x, y)) {
                auto era = static_cast<BurnMail::Windows::UiEra>(i);
                bool should_exit = false;
                if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Aero, &should_exit)) {
                    ShowToast(L"UI Not Available", L"That UI binary is not bundled in this package.");
                } else if (should_exit) {
                    really_quit_ = true;
                    tray_.Shutdown();
                    DestroyWindow(hwnd_);
                } else {
                    ShowToast(L"Preference Saved", BurnMail::Windows::UiEraDisplayName(era));
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
        }
        if (PtIn(overlay_refresh_rect_, x, y)) {
            int next_mins = BurnMail::UiCommon::NextAutoRefreshPreset(auto_refresh_minutes_);
            ConfigureAutoRefreshTimer(next_mins, true);
            ShowToast(L"Auto-Refresh Inbox", L"Interval: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(next_mins));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (PtIn(overlay_qr_rect_, x, y)) {
            auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(accounts_, auto_refresh_minutes_);
            BurnMail::WinUi::ShowConfigExportQrDialog(hwnd_, payload);
            return;
        }
        if (PtIn(overlay_ms_oauth_rect_, x, y)) {
            StartOutlookOAuthFlow(overlay_add_mode_ ? overlay_direct_proxy_ : current_direct_proxy_,
                                  overlay_add_mode_ ? GetEditUtf8(edit_acc_email_) : std::string());
            return;
        }
        if (PtIn(overlay_add_toggle_rect_, x, y)) {
            overlay_add_mode_ = !overlay_add_mode_;
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (overlay_add_mode_) {
            if (PtIn(overlay_proxy_rect_, x, y)) {
                overlay_direct_proxy_ = !overlay_direct_proxy_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            if (PtIn(overlay_save_rect_, x, y)) {
                SavedAccount acc;
                acc.email = GetEditUtf8(edit_acc_email_);
                acc.account_id = acc.email;
                acc.password = GetEditUtf8(edit_acc_pass_);
                acc.imap_host = GetEditUtf8(edit_acc_imap_);
                acc.smtp_host = GetEditUtf8(edit_acc_smtp_);
                acc.direct_proxy = overlay_direct_proxy_;
                if (acc.email.empty() || acc.imap_host.empty() || acc.password.empty()) {
                    ShowToast(L"Missing Fields", L"Fill Email, Password, and IMAP Host.");
                    return;
                }
                if (acc.smtp_host.empty()) acc.smtp_host = acc.imap_host;
                EnsureClientOpen(acc.direct_proxy);
                for (const auto& ex : accounts_) RegisterAccountInCore(ex);
                if (RegisterAccountInCore(acc)) {
                    SaveAccountToVault(acc);
                    bool found = false;
                    for (auto& ex : accounts_) if (ex.account_id == acc.account_id) { ex = acc; found = true; break; }
                    if (!found) accounts_.push_back(acc);
                    overlay_add_mode_ = false;
                    SetEditUtf8(edit_acc_email_, "");
                    SetEditUtf8(edit_acc_pass_, "");
                    LayoutNativeControls();
                    RebuildNavItems();
                    RefreshAccountFoldersAsync(acc.account_id, true);
                    SyncCurrentViewAsync();
                    ShowToast(L"Account Connected", Utf8ToW(acc.email.c_str()));
                }
                return;
            }
        } else {
            for (const auto& pair : overlay_remove_rects_) {
                if (PtIn(pair.second, x, y)) {
                    std::string rem = pair.first;
                    if (client_) bm_account_remove(client_, rem.c_str(), nullptr);
                    RemoveAccountFromVault(rem);
                    accounts_.erase(std::remove_if(accounts_.begin(), accounts_.end(),
                        [&](const SavedAccount& a) { return a.account_id == rem; }), accounts_.end());
                    folders_by_account_.erase(rem);
                    RebuildNavItems();
                    RefreshMessageList();
                    ShowToast(L"Account Removed", Utf8ToW(rem.c_str()));
                    return;
                }
            }
        }
        return;
    }

    // Aero Command Bar clicks
    for (const auto& b : cmd_buttons_) {
        if (b.enabled && PtIn(b.rect, x, y)) {
            switch (b.id) {
                case kCmdNew:      OpenCompose(true); break;
                case kCmdSync:     SyncCurrentViewAsync(); break;
                case kCmdReply:    OpenInlineReply(!inline_reply_open_); break;
                case kCmdRead:     if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); break;
                case kCmdStar:     if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); break;
                case kCmdAccounts: SetOverlayOpen(true); break;
                case kCmdGlass:
                    glass_idx_ = (glass_idx_ + 1) % kGlassPresetCount;
                    ApplyDwmBackdropForCurrentPreset();
                    SaveSettingsToRegistry();
                    ShowToast(L"Aero Glass Tint", kGlassPresets[glass_idx_].name);
                    break;
            }
            return;
        }
    }

    // Folder Nav selection
    float fx = FrameInset();
    float top_h = TopTotalH();
    float bot = client_h_ - fx - kStatusBarH;
    if (x >= fx && x < fx + nav_width_ && y >= top_h && y < bot) {
        for (const auto& item : nav_items_) {
            if (PtIn(item.rect, x, y) && !item.is_account) {
                active_nav_ = item;
                list_scroll_.JumpTo(0.0f);
                RefreshMessageList();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
    }

    // Filter pills
    for (int i = 0; i < 3; ++i) {
        if (PtIn(filter_rects_[i], x, y)) {
            filter_ = static_cast<FilterKind>(i);
            list_scroll_.JumpTo(0.0f);
            RefreshMessageList();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }

    // Message list click
    float items_top = top_h + kListHdrH + (syncing_ ? 29.0f : 0.0f);
    if (x > fx + nav_width_ && x <= fx + nav_width_ + list_width_ && y >= items_top && y < bot) {
        int idx = static_cast<int>((y - items_top + list_scroll_.pos) / kMsgRowH);
        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
            if (idx >= 0 && static_cast<size_t>(idx) < local_drafts_.size()) {
                OpenLocalDraftInCompose(local_drafts_[static_cast<size_t>(idx)].draft_id);
            }
            return;
        }
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
            if (compose_open_) OpenCompose(false);
            OpenInlineReply(false);
            LoadAndShowMessage(messages_[static_cast<size_t>(idx)]);
            return;
        }
    }

    // Compose mode buttons
    if (compose_open_) {
        if (PtIn(compose_save_draft_rect_, x, y)) { SaveCurrentDraft(); return; }
        if (PtIn(compose_discard_rect_, x, y)) {
            if (!active_draft_id_.empty() && client_) {
                BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                active_draft_id_.clear();
                RebuildNavItems();
                if (active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
            }
            OpenCompose(false);
            return;
        }
        if (PtIn(compose_attach_rect_, x, y)) { PickComposeAttachments(); return; }
        for (size_t i = 0; i < compose_att_rects_.size() && i < compose_attachments_.size(); ++i) {
            if (PtIn(compose_att_rects_[i], x, y)) {
                compose_attachments_.erase(compose_attachments_.begin() + static_cast<ptrdiff_t>(i));
                LayoutNativeControls();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
        if (PtIn(compose_md_rect_, x, y)) {
            compose_markdown_ = !compose_markdown_;
            if (compose_preview_) UpdateComposePreview();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (PtIn(compose_write_rect_, x, y)) { compose_preview_ = false; LayoutNativeControls(); InvalidateRect(hwnd_, nullptr, FALSE); return; }
        if (PtIn(compose_preview_rect_, x, y)) {
            compose_preview_ = true;
            reading_scroll_.JumpTo(0.0f);
            LayoutNativeControls();
            UpdateComposePreview();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (!accounts_.empty() && PtIn(compose_from_rect_, x, y)) {
            compose_from_idx_ = (compose_from_idx_ + 1) % static_cast<int>(accounts_.size());
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (PtIn(compose_send_rect_, x, y) && !sending_ && !accounts_.empty()) {
            const auto& from = accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))];
            SendMailAsync(from.account_id, GetEditUtf8(edit_compose_to_), GetEditUtf8(edit_compose_subj_),
                          GetEditUtf8(edit_compose_body_), "", false, compose_markdown_);
            return;
        }
        return;
    }

    // Inline Reply buttons
    if (inline_reply_open_) {
        if (PtIn(inline_discard_rect_, x, y)) { OpenInlineReply(false); return; }
        if (PtIn(inline_send_rect_, x, y) && !sending_ && has_active_msg_) {
            std::string subj = active_msg_.subject;
            if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
            SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                          GetEditUtf8(edit_inline_reply_), active_msg_.message_id, true, true);
            return;
        }
    }

    // Received attachment chip click -> Save As & Download
    if (has_active_msg_) {
        for (const auto& pair : read_att_rects_) {
            if (PtIn(pair.second, x, y)) {
                DownloadAndSaveAttachment(pair.first);
                return;
            }
        }
    }

    // Link click inside Direct2D HTML body
    if (has_active_msg_ && PtIn(html_area_rect_, x, y)) {
        float lx = x - (html_area_rect_.left + 14.0f);
        float ly = y - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
        std::string url = html_canvas_.HitTestLink(lx, ly);
        if (!url.empty()) {
            std::wstring wurl = Utf8ToW(url.c_str());
            ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowToast(L"Opened Link", wurl);
        }
    }
}

void AeroApp::OnLButtonDblClk(float x, float y) {
    float fx = FrameInset();
    float top_h = TopTotalH();
    float bot = client_h_ - fx - kStatusBarH;
    if (!overlay_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument() && PtIn(html_area_rect_, x, y)) {
        float lx = x - (html_area_rect_.left + 14.0f);
        float ly = y - (html_area_rect_.top + 12.0f) + reading_scroll_.pos;
        html_canvas_.SelectWord(lx, ly);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (y >= top_h && y < bot) {
        if (std::fabs(x - (fx + nav_width_)) <= 6.0f) {
            nav_width_ = 236.0f; LayoutNativeControls(); SaveSettingsToRegistry(); InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (std::fabs(x - (fx + nav_width_ + list_width_)) <= 6.0f) {
            list_width_ = 352.0f; LayoutNativeControls(); SaveSettingsToRegistry(); InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void AeroApp::OnMouseWheel(float x, float, int delta) {
    float fx = FrameInset();
    float step = -static_cast<float>(delta) * 0.72f;
    if (x < fx + nav_width_) nav_scroll_.AddDelta(step);
    else if (x <= fx + nav_width_ + list_width_) list_scroll_.AddDelta(step);
    else reading_scroll_.AddDelta(step);
    EnsureAnimLoop();
}

void AeroApp::OnKeyDown(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (vk == VK_ESCAPE) {
        if (overlay_open_) SetOverlayOpen(false);
        else if (inline_reply_open_) OpenInlineReply(false);
        else if (compose_open_) OpenCompose(false);
        return;
    }
    if (vk == VK_F5) { SyncCurrentViewAsync(); return; }
    if (ctrl && vk == 'C' && GetFocus() == hwnd_ && !overlay_open_ && !compose_open_ && html_canvas_.HasSelection()) {
        if (BurnMail::WinCommon::CopyUtf8ToClipboard(hwnd_, html_canvas_.SelectedText())) {
            ShowToast(L"Copied", L"Selected text copied to clipboard");
        }
        return;
    }
    if (ctrl && vk == 'A' && GetFocus() == hwnd_ && !overlay_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()) {
        html_canvas_.SelectAll();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (ctrl && vk == 'N') { OpenCompose(true); return; }
    if (ctrl && vk == 'F') { if (edit_search_) SetFocus(edit_search_); return; }
    if (ctrl && vk == 'R') { if (has_active_msg_) OpenInlineReply(true); return; }
    if (ctrl && vk == 'Q') { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); return; }
    if (ctrl && vk == VK_SPACE && compose_open_) { TriggerComposeCompletion(); return; }
    if (ctrl && vk == VK_RETURN && !sending_) {
        if (compose_open_ && !accounts_.empty()) {
            const auto& from = accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))];
            SendMailAsync(from.account_id, GetEditUtf8(edit_compose_to_), GetEditUtf8(edit_compose_subj_),
                          GetEditUtf8(edit_compose_body_), "", false, compose_markdown_);
        } else if (inline_reply_open_ && has_active_msg_) {
            std::string subj = active_msg_.subject;
            if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
            SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                          GetEditUtf8(edit_inline_reply_), active_msg_.message_id, true, true);
        }
    }
}

void AeroApp::SetOverlayOpen(bool open) {
    overlay_open_ = open;
    overlay_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.24f);
    LayoutNativeControls();
    EnsureAnimLoop();
}

void AeroApp::ShowToast(const std::wstring& title, const std::wstring& body) {
    toast_title_ = title;
    toast_body_ = body;
    toast_hold_sec_ = 3.0f;
    toast_anim_.AnimateTo(1.0f, 0.24f);
    EnsureAnimLoop();
}

void BURNMAIL_CALL AeroApp::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data) {
    BurnMail::UiCommon::PersistRefreshedTokensToVault<SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<AeroApp*>(user_data);
    if (!self || !account_id || !new_tokens) return;
    std::string aid = account_id;
    std::string at = (new_tokens->access_token) ? new_tokens->access_token : "";
    std::string rt = (new_tokens->refresh_token) ? new_tokens->refresh_token : "";
    int64_t exp = new_tokens->expires_at_ms;
    self->PostUiTask([self, aid, at, rt, exp]() {
        for (auto& a : self->accounts_) {
            if (a.account_id == aid) {
                if (!at.empty()) a.access_token = at;
                if (!rt.empty()) a.refresh_token = rt;
                if (exp > 0) a.token_expires_at_ms = exp;
                break;
            }
        }
    });
}

void AeroApp::ConfigureAutoRefreshTimer(int minutes, bool persist) {
    auto_refresh_minutes_ = BurnMail::UiCommon::NormalizeAutoRefreshMinutes(minutes);
    if (persist) {
        BurnMail::UiCommon::SaveAutoRefreshMinutes(auto_refresh_minutes_);
    }
    if (!hwnd_) return;
    KillTimer(hwnd_, kAutoRefreshTimerId);
    if (auto_refresh_minutes_ > 0) {
        SetTimer(hwnd_, kAutoRefreshTimerId, static_cast<UINT>(auto_refresh_minutes_) * 60000u, nullptr);
    }
}

void AeroApp::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email) {
    if (oauth_in_progress_) {
        ShowToast(L"Microsoft Sign-In", L"Sign-in is already waiting in your browser.");
        return;
    }
    oauth_in_progress_ = true;
    status_text_ = L"Waiting for Microsoft sign-in...";
    ShowToast(L"Sign in with Microsoft", L"Complete sign-in in your browser to connect Outlook.");
    InvalidateRect(hwnd_, nullptr, FALSE);

    std::thread([this, direct_proxy, hint_email]() {
        auto res = BurnMail::UiCommon::RunOutlookOAuthSignIn<SavedAccount>(direct_proxy, hint_email);
        PostUiTask([this, res = std::move(res)]() mutable {
            oauth_in_progress_ = false;
            if (!res.ok) {
                status_text_ = L"Sign-in failed";
                ShowToast(L"Microsoft Sign-In Failed", Utf8ToW(res.error.c_str()));
                return;
            }
            if (!EnsureClientOpen(res.account.direct_proxy)) return;
            for (const auto& ex : accounts_) RegisterAccountInCore(ex);
            if (!RegisterAccountInCore(res.account)) return;

            SaveAccountToVault(res.account);
            bool found = false;
            for (auto& ex : accounts_) {
                if (ex.account_id == res.account.account_id) { ex = res.account; found = true; break; }
            }
            if (!found) accounts_.push_back(res.account);

            overlay_add_mode_ = false;
            LayoutNativeControls();
            RebuildNavItems();
            RefreshAccountFoldersAsync(res.account.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(L"Outlook Connected", Utf8ToW(res.account.email.c_str()));
        });
    }).detach();
}

void AeroApp::SyncIdleWatchers() {
    auto alive = alive_;
    idle_watch_.SetCallback([this, alive](const std::string& acc_id, const std::string& folder_id, bm_watch_event_kind_t kind) {
        if (!alive->load(std::memory_order_acquire)) return;
        if (kind == BM_WATCH_NEW_MAIL || kind == BM_WATCH_FLAGS_CHANGED) {
            PostUiTask([this, alive, acc_id, folder_id, kind]() {
                if (!alive->load(std::memory_order_acquire) || !client_) return;
                if (kind == BM_WATCH_NEW_MAIL) {
                    tray_.ShowNotification(
                        L"New Mail",
                        L"New message arrived in " + Utf8ToW(EmailForAccountId(acc_id).c_str()) + L" (" + Utf8ToW(folder_id.c_str()) + L")");
                }
                if (!syncing_) SyncCurrentViewAsync();
            });
        }
    });
    std::vector<std::string> ids;
    ids.reserve(accounts_.size());
    for (const auto& a : accounts_) ids.push_back(a.account_id);
    idle_watch_.SyncAccounts(client_, ids);
}

bool AeroApp::EnsureClientOpen(bool direct_proxy) {
    if (client_ && current_direct_proxy_ == direct_proxy) return true;
    idle_watch_.StopAll();
    if (client_) { bm_client_destroy(client_); client_ = nullptr; }
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    std::string db_path = BurnMail::WinCommon::ResolveAppDataDbPath("burnmail_aero.db");
    opts.db_path = db_path.c_str();
    opts.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &AeroApp::OnTokenRefreshedStatic;
    opts.user_data = this;
    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Core open failed"));
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    html_canvas_.SetDirectProxy(direct_proxy);
    preview_canvas_.SetDirectProxy(direct_proxy);
    return true;
}

bool AeroApp::RegisterAccountInCore(const SavedAccount& acc) {
    if (!client_) return false;
    bm_error_t* err = nullptr;
    if (BurnMail::UiCommon::UpsertAccountToClient(client_, acc, &err) != BM_OK) {
        ShowToast(L"Account Error", Utf8ToW(err ? err->message : "Account upsert failed"));
        bm_error_free(err);
        return false;
    }
    return true;
}

std::string AeroApp::EmailForAccountId(const std::string& id) const {
    for (const auto& a : accounts_) if (a.account_id == id) return a.email;
    return id;
}

void AeroApp::RebuildNavItems() {
    nav_items_.clear();
    local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
    std::wstring dlbl = local_drafts_.empty()
        ? L"Local Drafts"
        : (L"Local Drafts (" + std::to_wstring(local_drafts_.size()) + L")");
    if (accounts_.empty()) {
        SyncIdleWatchers();
        nav_items_.push_back({ false, false, "", "__LOCAL_DRAFTS__", "Local Drafts", dlbl, BM_FOLDER_DRAFTS, 0, {} });
        return;
    }
    SyncIdleWatchers();
    nav_items_.push_back({ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", BM_FOLDER_ALL, 0, {} });
    nav_items_.push_back({ false, false, "", "__LOCAL_DRAFTS__", "Local Drafts", dlbl, BM_FOLDER_DRAFTS, 0, {} });
    for (const auto& acc : accounts_) {
        nav_items_.push_back({ false, true, acc.account_id, "", acc.email, Utf8ToW(acc.email.c_str()), BM_FOLDER_CUSTOM, 0, {} });
        auto it = folders_by_account_.find(acc.account_id);
        if (it != folders_by_account_.end() && !it->second.empty()) {
            for (const auto& f : it->second) {
                nav_items_.push_back({ false, false, acc.account_id, f.folder_id, f.display_name, Utf8ToW(f.display_name.c_str()), f.role, 1, {} });
            }
        } else {
            nav_items_.push_back({ false, false, acc.account_id, "INBOX", "INBOX", L"INBOX", BM_FOLDER_INBOX, 1, {} });
        }
    }
}

void AeroApp::RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote) {
    if (!client_ || account_id.empty()) return;
    std::thread([this, account_id, refresh_remote]() {
        bm_folder_list_t* folders = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_list_folders(client_, account_id.c_str(), refresh_remote, nullptr, &folders, &err);
        std::vector<FolderEntry> entries;
        if (st == BM_OK && folders) {
            for (size_t i = 0; i < folders->count; ++i) {
                FolderEntry fe;
                fe.folder_id = folders->items[i].folder_id ? folders->items[i].folder_id : "";
                fe.display_name = folders->items[i].display_name ? folders->items[i].display_name : fe.folder_id;
                fe.role = folders->items[i].role;
                entries.push_back(std::move(fe));
            }
            bm_folder_list_free(folders);
        }
        bm_error_free(err);
        PostUiTask([this, account_id, st, refresh_remote, entries = std::move(entries)]() mutable {
            if (st != BM_OK || (entries.empty() && !refresh_remote)) return;
            folders_by_account_[account_id] = std::move(entries);
            RebuildNavItems();
            status_text_ = L"Connected";
        });
    }).detach();
}

void AeroApp::RefreshMessageList() {
    messages_.clear();
    if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        for (const auto& d : local_drafts_) {
            MsgEntry e;
            e.account_id = d.account_id;
            e.folder_id  = "__LOCAL_DRAFTS__";
            e.uid        = d.draft_id;
            e.from_email = d.format;
            e.from_name  = d.to.empty() ? "(No recipient)" : ("To: " + d.to);
            e.subject    = d.subject.empty() ? "(No Subject)" : d.subject;
            e.snippet    = d.body;
            e.date_ms    = d.updated_ms;
            e.flags      = BM_FLAG_SEEN | BM_FLAG_DRAFT;
            messages_.push_back(std::move(e));
        }
        return;
    }
    if (!client_ || accounts_.empty()) return;
    std::string q = GetEditUtf8(edit_search_);
    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = active_nav_.is_unified
        ? bm_query_unified_messages(client_, BM_FOLDER_INBOX, q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err)
        : bm_query_messages(client_, active_nav_.account_id.c_str(), active_nav_.folder_id.c_str(), q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err);
    bm_error_free(err);
    if (st != BM_OK || !list) return;

    for (size_t i = 0; i < list->count; ++i) {
        const auto& m = list->items[i];
        bool unread = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;
        if (filter_ == FilterKind::Unread && !unread) continue;
        if (filter_ == FilterKind::Starred && !starred) continue;

        MsgEntry e;
        e.account_id = (m.account_id && m.account_id[0]) ? m.account_id : active_nav_.account_id;
        e.folder_id  = (m.folder_id && m.folder_id[0]) ? m.folder_id : active_nav_.folder_id;
        e.uid        = m.message_uid ? m.message_uid : "";
        e.from_email = m.from.email ? m.from.email : "";
        e.from_name  = (m.from.display_name && m.from.display_name[0]) ? m.from.display_name : e.from_email;
        e.subject    = (m.subject && m.subject[0]) ? m.subject : "(no subject)";
        e.snippet    = m.snippet ? m.snippet : "";
        e.message_id = m.message_id ? m.message_id : "";
        e.date_ms    = m.date_ms;
        e.flags      = m.flags;
        if (has_active_msg_ && active_msg_.account_id == e.account_id && active_msg_.folder_id == e.folder_id && active_msg_.uid == e.uid) {
            active_msg_.flags = e.flags;
        }
        messages_.push_back(std::move(e));
    }
    bm_message_summary_list_free(list);
}

void AeroApp::SyncCurrentViewAsync() {
    if (!client_ || accounts_.empty() || syncing_) return;
    syncing_ = true;
    marquee_time_ = 0.0f;
    status_text_ = active_nav_.is_unified ? L"Syncing all inboxes..." : L"Syncing...";
    EnsureAnimLoop();

    bool unified = active_nav_.is_unified;
    std::string target_folder = active_nav_.folder_id;
    std::vector<std::string> aids;
    if (unified) for (const auto& a : accounts_) aids.push_back(a.account_id);
    else aids.push_back(active_nav_.account_id);

    std::thread([this, unified, target_folder, aids = std::move(aids)]() {
        std::wstring first_err;
        for (const auto& aid : aids) {
            bm_error_t* err = nullptr;
            bm_status_t st = bm_sync_folder(client_, aid.c_str(), unified ? "INBOX" : target_folder.c_str(), 25, nullptr, nullptr, nullptr, &err);
            if (st != BM_OK && first_err.empty()) first_err = Utf8ToW(err ? err->message : "Sync failed");
            bm_error_free(err);
        }
        PostUiTask([this, first_err]() {
            syncing_ = false;
            RefreshMessageList();
            if (!first_err.empty()) { status_text_ = L"Sync issue"; ShowToast(L"Sync Warning", first_err); }
            else status_text_ = L"Up to date";
        });
    }).detach();
}

void AeroApp::LoadAndShowMessage(const MsgEntry& msg) {
    if (!client_) return;
    active_msg_ = msg;
    has_active_msg_ = true;
    active_is_plain_ = true;
    active_plain_ = "Loading message...";
    active_html_.clear();
    active_attachments_.clear();
    read_att_rects_.clear();
    html_canvas_.ClearInlineAssets();
    reading_scroll_.JumpTo(0.0f);
    LayoutNativeControls();
    float fx = FrameInset();
    RenderActiveBody(std::max(260.0f, client_w_ - fx * 2.0f - nav_width_ - list_width_ - 72.0f));
    InvalidateRect(hwnd_, nullptr, FALSE);

    uint64_t seq = msg_load_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    auto alive = alive_;
    bm_client_t* cli = client_;

    std::thread([this, alive, cli, msg, seq]() {
        bm_message_detail_t* detail = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_message(cli, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(), nullptr, &detail, &err);
        if (!alive->load(std::memory_order_acquire)) {
            if (detail) bm_message_detail_free(detail);
            bm_error_free(err);
            return;
        }
        if (st != BM_OK || !detail) {
            std::wstring em = Utf8ToW(err ? err->message : "Could not read message");
            bm_error_free(err);
            PostUiTask([this, alive, seq, em]() {
                if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                ShowToast(L"Load Failed", em);
            });
            return;
        }
        bm_error_free(err);

        MsgEntry loaded = msg;
        loaded.flags = detail->summary.flags;
        if (detail->summary.message_id) loaded.message_id = detail->summary.message_id;
        bool is_plain = true;
        std::string html_body, plain_body;
        if (detail->body_html && detail->body_html[0]) {
            is_plain = false;
            html_body = detail->body_html;
        } else {
            is_plain = true;
            plain_body = (detail->body_plain && detail->body_plain[0]) ? detail->body_plain : "(empty message)";
        }

        std::vector<std::pair<std::string, std::string>> inline_parts;
        for (size_t i = 0; i < detail->attachment_count; ++i) {
            const auto& att = detail->attachments[i];
            if (att.part_id && att.part_id[0] && att.content_id && att.content_id[0]) {
                inline_parts.emplace_back(att.part_id, att.content_id);
            }
        }
        auto visible_atts = BurnMail::UiCommon::ExtractVisibleAttachments(detail);
        bm_message_detail_free(detail);

        PostUiTask([this, alive, seq, loaded, is_plain, html_body, plain_body, visible_atts = std::move(visible_atts)]() mutable {
            if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
            active_msg_ = std::move(loaded);
            has_active_msg_ = true;
            active_is_plain_ = is_plain;
            active_html_ = std::move(html_body);
            active_plain_ = std::move(plain_body);
            active_attachments_ = std::move(visible_atts);
            reading_scroll_.JumpTo(0.0f);
            LayoutNativeControls();
            float fx2 = FrameInset();
            RenderActiveBody(std::max(260.0f, client_w_ - fx2 * 2.0f - nav_width_ - list_width_ - 72.0f));
            reading_fade_anim_.Restart(0.0f, 1.0f, 0.24f);
            EnsureAnimLoop();
        });

        if (!inline_parts.empty() && alive->load(std::memory_order_acquire)) {
            auto assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, msg.account_id, msg.folder_id, msg.uid, inline_parts);
            if (!assets.empty() && alive->load(std::memory_order_acquire)) {
                PostUiTask([this, alive, seq, assets = std::move(assets)]() mutable {
                    if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                    html_canvas_.SetInlineAssets(std::move(assets));
                    float fx2 = FrameInset();
                    html_canvas_.Layout(std::max(260.0f, client_w_ - fx2 * 2.0f - nav_width_ - list_width_ - 72.0f), true);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                });
            }
        }
    }).detach();
}

void AeroApp::RenderActiveBody(float viewport_w) {
    std::string html = active_html_;
    if (active_is_plain_) {
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14px;line-height:1.65;margin:0'>"
             + EscapeHtml(active_plain_) + "</body></html>";
    }
    html_canvas_.LoadHtml(html, viewport_w);
}

void AeroApp::ToggleMessageFlag(const MsgEntry& msg, uint32_t flag) {
    if (!client_) return;
    bool has_it = (msg.flags & flag) != 0;
    status_text_ = L"Updating...";
    InvalidateRect(hwnd_, nullptr, FALSE);
    std::thread([this, msg, add_f = has_it ? 0u : flag, rem_f = has_it ? flag : 0u]() {
        const char* uid_ptr = msg.uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, msg.account_id.c_str(), msg.folder_id.c_str(), &uid_ptr, 1, add_f, rem_f, nullptr, &err);
        std::wstring em = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        PostUiTask([this, st, em]() {
            if (st == BM_OK) { status_text_ = L"Updated"; RefreshMessageList(); }
            else { status_text_ = L"Update failed"; ShowToast(L"Flag Error", em); }
        });
    }).detach();
}

void AeroApp::OpenCompose(bool open) {
    if (open && accounts_.empty()) {
        ShowToast(L"No Account", L"Add an account in Accounts first.");
        SetOverlayOpen(true);
        return;
    }
    compose_open_ = open;
    compose_preview_ = false;
    if (open) {
        active_draft_id_.clear();
        OpenInlineReply(false);
        SetEditUtf8(edit_compose_to_, "");
        SetEditUtf8(edit_compose_subj_, "");
        SetEditUtf8(edit_compose_body_, "");
        compose_attachments_.clear();
    }
    LayoutNativeControls();
    if (open && edit_compose_to_) SetFocus(edit_compose_to_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AeroApp::SaveCurrentDraft() {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    d.draft_id = active_draft_id_;
    if (!accounts_.empty()) {
        d.account_id = accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))].account_id;
    }
    d.to          = GetEditUtf8(edit_compose_to_);
    d.subject     = GetEditUtf8(edit_compose_subj_);
    d.body        = GetEditUtf8(edit_compose_body_);
    d.format      = compose_markdown_ ? "markdown" : "plain";
    d.attachments = compose_attachments_;
    if (d.to.empty() && d.subject.empty() && d.body.empty() && d.attachments.empty()) {
        ShowToast(L"Empty Draft", L"Write something before saving.");
        return;
    }
    std::string err;
    std::string id = BurnMail::UiCommon::SaveLocalDraft(client_, d, &err);
    if (!id.empty()) {
        active_draft_id_ = id;
        RebuildNavItems();
        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
        ShowToast(L"Draft Saved", L"Saved offline in local SQLite.");
    } else {
        ShowToast(L"Save Failed", Utf8ToW(err.c_str()));
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AeroApp::OpenLocalDraftInCompose(const std::string& draft_id) {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    if (!BurnMail::UiCommon::LoadLocalDraft(client_, draft_id, d)) {
        ShowToast(L"Draft Missing", L"Could not load draft.");
        return;
    }
    active_draft_id_ = d.draft_id;
    compose_open_    = true;
    compose_preview_ = false;
    OpenInlineReply(false);
    SetEditUtf8(edit_compose_to_, d.to);
    SetEditUtf8(edit_compose_subj_, d.subject);
    SetEditUtf8(edit_compose_body_, d.body);
    compose_markdown_ = (d.format != "plain");
    compose_attachments_ = std::move(d.attachments);
    LayoutNativeControls();
    if (edit_compose_body_) SetFocus(edit_compose_body_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AeroApp::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att) {
    if (!client_ || !has_active_msg_) return;
    std::string dest = BurnMail::UiCommon::PickSaveAttachmentPathWin(hwnd_, att.filename);
    if (dest.empty()) return;

    status_text_ = L"Downloading attachment...";
    InvalidateRect(hwnd_, nullptr, FALSE);
    MsgEntry msg = active_msg_;
    auto alive = alive_;
    bm_client_t* cli = client_;
    std::thread([this, alive, cli, msg, att, dest]() {
        uint8_t* bytes = nullptr;
        size_t len = 0;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_attachment(cli, msg.account_id.c_str(), msg.folder_id.c_str(),
                                             msg.uid.c_str(), att.part_id.c_str(), nullptr, &bytes, &len, &err);
        std::string err_msg;
        bool ok = false;
        if (st == BM_OK) {
            ok = BurnMail::UiCommon::WriteBytesToFile(dest, bytes, len, err_msg);
        } else {
            err_msg = (err && err->message) ? err->message : "Failed to download attachment.";
        }
        bm_bytes_free(bytes);
        bm_error_free(err);
        if (!alive->load(std::memory_order_acquire)) return;
        PostUiTask([this, alive, ok, filename = att.filename, err_msg]() {
            if (!alive->load(std::memory_order_acquire)) return;
            if (ok) {
                status_text_ = L"Attachment saved";
                ShowToast(L"Attachment Saved", Utf8ToW(filename.c_str()));
            } else {
                status_text_ = L"Download failed";
                ShowToast(L"Download Failed", Utf8ToW(err_msg.c_str()));
            }
        });
    }).detach();
}

void AeroApp::PickComposeAttachments() {
    auto paths = BurnMail::UiCommon::PickFilesToAttachWin(hwnd_);
    if (paths.empty()) return;
    std::string last_err;
    int added = 0;
    for (const auto& p : paths) {
        BurnMail::UiCommon::DraftAttachment da;
        if (BurnMail::UiCommon::ReadFileToDraftAttachment(p, da, last_err)) {
            compose_attachments_.push_back(std::move(da));
            ++added;
        }
    }
    if (added > 0) {
        LayoutNativeControls();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (!last_err.empty()) {
        ShowToast(L"Attachment Warning", Utf8ToW(last_err.c_str()));
    }
}

void AeroApp::OpenInlineReply(bool open) {
    inline_reply_open_ = open;
    if (open) SetEditUtf8(edit_inline_reply_, "");
    inline_reply_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.24f);
    LayoutNativeControls();
    EnsureAnimLoop();
}

void AeroApp::UpdateComposePreview() {
    std::string body = GetEditUtf8(edit_compose_body_);
    if (body.empty()) body = "*Nothing to preview yet...*";
    std::string html;
    std::unordered_map<std::string, std::vector<uint8_t>> assets;
    bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                     body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
    if (compose_markdown_) {
        bm_compiled_markdown_t* res = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = BM_ERR_INTERNAL;
        if (is_typst) {
            bm_typst_options_t topts{};
            topts.struct_size = sizeof(topts);
            topts.flags       = BM_TYPST_DEFAULT;
            st = bm_typst_compile(body.data(), body.size(), &topts, &res, &err);
        } else {
            BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 14.5f };
            bm_markdown_options_t opts{};
            opts.struct_size    = sizeof(opts);
            opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
            opts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
            opts.math_user_data = &math_cfg;
            st = bm_markdown_compile(body.data(), body.size(), &opts, &res, &err);
        }
        if (st == BM_OK && res && res->html) {
            html = res->html;
            for (size_t i = 0; i < res->inline_asset_count; ++i) {
                const auto& a = res->inline_assets[i];
                if (a.content_id && a.data && a.data_len > 0) {
                    assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
                }
            }
        }
        bm_error_free(err);
        bm_compiled_markdown_free(res);
    } else {
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14px;line-height:1.65;margin:0'>"
             + EscapeHtml(body) + "</body></html>";
    }
    preview_canvas_.SetInlineAssets(std::move(assets));
    preview_canvas_.LoadHtml(html, std::max(260.0f, client_w_ - nav_width_ - list_width_ - 80.0f));
}

void AeroApp::ScheduleComposeLspSync() {
    if (!compose_open_ || !compose_markdown_) return;
    std::string body = GetEditUtf8(edit_compose_body_);
    bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                     body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";
    uint64_t seq = lsp_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    std::thread([this, lang, body, seq]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(280));
        if (lsp_seq_.load(std::memory_order_acquire) != seq) return;
        auto snap = lsp_.SyncAndDiagnose(lang, body);
        std::wstring msg = Utf8ToW(BurnMail::UiCommon::EditorLspController::FormatStatusLine(snap).c_str());
        PostUiTask([this, seq, msg = std::move(msg)]() {
            if (lsp_seq_.load(std::memory_order_acquire) != seq || !compose_open_) return;
            status_text_ = msg;
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    }).detach();
}

void AeroApp::TriggerComposeCompletion() {
    if (!compose_open_ || !compose_markdown_ || !edit_compose_body_) return;
    DWORD sel_start = 0, sel_end = 0;
    SendMessageW(edit_compose_body_, EM_GETSEL, reinterpret_cast<WPARAM>(&sel_start), reinterpret_cast<LPARAM>(&sel_end));
    int len = GetWindowTextLengthW(edit_compose_body_);
    std::wstring wfull(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
    GetWindowTextW(edit_compose_body_, wfull.data(), len + 1);
    wfull.resize(static_cast<size_t>(std::max(0, len)));

    size_t wpos = std::min<size_t>(sel_end, wfull.size());
    std::string pre_utf8 = WToUtf8(wfull.substr(0, wpos));
    std::string full_utf8 = WToUtf8(wfull);
    bool is_typst = (full_utf8.rfind("#import", 0) == 0 || full_utf8.rfind("#include", 0) == 0 ||
                     full_utf8.rfind("#set ", 0) == 0 || full_utf8.rfind("#show ", 0) == 0 || full_utf8.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";

    std::thread([this, lang, full_utf8, cursor_bytes = pre_utf8.size()]() {
        auto items = lsp_.Complete(lang, full_utf8, cursor_bytes);
        if (items.empty()) return;
        PostUiTask([this, items = std::move(items)]() {
            if (!compose_open_ || !edit_compose_body_) return;
            HMENU menu = CreatePopupMenu();
            size_t cnt = std::min<size_t>(items.size(), 12);
            for (size_t i = 0; i < cnt; ++i) {
                std::string lbl = items[i].detail.empty() ? items[i].label : (items[i].label + "   — " + items[i].detail);
                AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(i + 1), Utf8ToW(lbl.c_str()).c_str());
            }
            POINT pt{};
            if (!GetCaretPos(&pt)) { pt = { 24, 24 }; }
            ClientToScreen(edit_compose_body_, &pt);
            int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y + 18, 0, hwnd_, nullptr);
            DestroyMenu(menu);
            if (picked >= 1 && static_cast<size_t>(picked) <= cnt) {
                DWORD s0 = 0, s1 = 0;
                SendMessageW(edit_compose_body_, EM_GETSEL, reinterpret_cast<WPARAM>(&s0), reinterpret_cast<LPARAM>(&s1));
                int wlen = GetWindowTextLengthW(edit_compose_body_);
                std::wstring wf(static_cast<size_t>(std::max(0, wlen)) + 1, L'\0');
                GetWindowTextW(edit_compose_body_, wf.data(), wlen + 1);
                wf.resize(static_cast<size_t>(std::max(0, wlen)));
                std::string pre = WToUtf8(wf.substr(0, std::min<size_t>(s1, wf.size())));
                size_t tok_start = pre.size();
                BurnMail::UiCommon::ExtractTokenPrefix(pre, pre.size(), &tok_start);
                std::wstring wtok = Utf8ToW(pre.substr(tok_start).c_str());
                DWORD repl_start = (s1 >= wtok.size()) ? static_cast<DWORD>(s1 - wtok.size()) : 0;
                SendMessageW(edit_compose_body_, EM_SETSEL, repl_start, s1);
                std::wstring wins = Utf8ToW(items[static_cast<size_t>(picked - 1)].insert_text.c_str());
                SendMessageW(edit_compose_body_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(wins.c_str()));
            }
        });
    }).detach();
}

void AeroApp::SendMailAsync(
    const std::string& from_account_id, const std::string& to, const std::string& subject,
    const std::string& body, const std::string& in_reply_to, bool is_inline, bool compile_markdown
) {
    if (!client_ || from_account_id.empty()) return;
    if (to.empty()) { ShowToast(L"Missing Recipient", L"Enter a recipient email address."); return; }
    sending_ = true;
    status_text_ = L"Sending...";
    InvalidateRect(hwnd_, nullptr, FALSE);

    auto user_atts = is_inline ? std::vector<BurnMail::UiCommon::DraftAttachment>{} : compose_attachments_;
    std::thread([this, from_account_id, to, subject, body, in_reply_to, is_inline, compile_markdown, user_atts = std::move(user_atts)]() {
        bm_compiled_markdown_t* compiled = nullptr;
        std::vector<bm_attachment_input_t> all_atts;
        if (compile_markdown) {
            bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                             body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
            bm_error_t* merr = nullptr;
            bm_status_t cst = BM_ERR_INTERNAL;
            if (is_typst) {
                bm_typst_options_t topts{};
                topts.struct_size = sizeof(topts);
                topts.flags       = BM_TYPST_DEFAULT;
                cst = bm_typst_compile(body.data(), body.size(), &topts, &compiled, &merr);
            } else {
                BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 14.5f };
                bm_markdown_options_t mopts{};
                mopts.struct_size    = sizeof(mopts);
                mopts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
                mopts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
                mopts.math_user_data = &math_cfg;
                cst = bm_markdown_compile(body.data(), body.size(), &mopts, &compiled, &merr);
            }
            if (cst == BM_OK && compiled) {
                for (size_t i = 0; i < compiled->inline_asset_count; ++i) {
                    const auto& a = compiled->inline_assets[i];
                    all_atts.push_back({ a.filename, a.mime_type, a.data, a.data_len, a.content_id, true });
                }
            }
            bm_error_free(merr);
        }
        for (const auto& ua : user_atts) {
            all_atts.push_back({
                ua.filename.c_str(),
                ua.mime_type.c_str(),
                ua.bytes.empty() ? nullptr : ua.bytes.data(),
                ua.bytes.size(),
                nullptr,
                false
            });
        }

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        draft.subject = subject.c_str();
        draft.body_plain = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) draft.body_html = compiled->html;
        if (!all_atts.empty()) { draft.attachments = all_atts.data(); draft.attachment_count = all_atts.size(); }
        if (!in_reply_to.empty()) { draft.in_reply_to = in_reply_to.c_str(); draft.references = in_reply_to.c_str(); }

        bm_error_t* err = nullptr;
        bm_status_t st = bm_send_message(client_, from_account_id.c_str(), &draft, nullptr, &err);
        std::wstring em = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        bm_compiled_markdown_free(compiled);

        PostUiTask([this, st, em, is_inline]() {
            sending_ = false;
            if (st == BM_OK) {
                status_text_ = L"Sent";
                if (is_inline) OpenInlineReply(false);
                else {
                    if (!active_draft_id_.empty() && client_) {
                        BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                        active_draft_id_.clear();
                        RebuildNavItems();
                        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
                    }
                    compose_attachments_.clear();
                    OpenCompose(false);
                }
                ShowToast(L"Message Sent", L"Delivered via SMTP.");
            } else {
                status_text_ = L"Send failed";
                ShowToast(L"Send Failed", em);
            }
        });
    }).detach();
}

void AeroApp::SaveSettingsToRegistry() const {
    DWORD g  = static_cast<DWORD>(glass_idx_);
    DWORD nw = static_cast<DWORD>(nav_width_ + 0.5f);
    DWORD lw = static_cast<DWORD>(list_width_ + 0.5f);
    DWORD bm = static_cast<DWORD>(blur_mode_);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"GlassBlurMode", REG_DWORD, &bm, sizeof(bm));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"GlassPreset", REG_DWORD, &g, sizeof(g));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"NavWidth", REG_DWORD, &nw, sizeof(nw));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"ListWidth", REG_DWORD, &lw, sizeof(lw));
}

void AeroApp::LoadSettingsFromRegistry() {
    DWORD val = 0, cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"GlassPreset", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val < static_cast<DWORD>(kGlassPresetCount)) glass_idx_ = static_cast<int>(val);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"NavWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 170 && val <= 400) nav_width_ = static_cast<float>(val);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"ListWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 240 && val <= 560) list_width_ = static_cast<float>(val);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Aero", L"GlassBlurMode", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val < static_cast<DWORD>(kGlassBlurModeCount)) blur_mode_ = static_cast<GlassBlurMode>(val);
}

} // namespace BurnMail::Aero
