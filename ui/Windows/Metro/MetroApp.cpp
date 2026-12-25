#include "MetroApp.h"
#include "../Common/WinMathPngRenderer.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <thread>

namespace BurnMail::Metro {
namespace {

constexpr UINT WM_APP_UITASK = WM_APP + 1;
constexpr UINT_PTR kAnimTimerId = 1001;

constexpr float kTopChromeH = 32.0f;
constexpr float kAppBarH    = 88.0f;
constexpr float kFlyoutW    = 346.0f;
constexpr float kMsgRowH    = 88.0f;

constexpr int kCmdReply   = 101;
constexpr int kCmdRead    = 102;
constexpr int kCmdStar    = 103;
constexpr int kCmdAppBar  = 104;

constexpr int kAppBarSync     = 201;
constexpr int kAppBarNew      = 202;
constexpr int kAppBarReply    = 203;
constexpr int kAppBarRead     = 204;
constexpr int kAppBarStar     = 205;
constexpr int kAppBarTheme    = 206;
constexpr int kAppBarSettings = 207;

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
    if (p) {
        p->Release();
        p = nullptr;
    }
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
    std::wstring w = Utf8ToW(s.c_str());
    SetWindowTextW(edit, w.c_str());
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
    return L"M";
}

} // namespace

MetroApp::MetroApp() {
    QueryPerformanceFrequency(&qpc_freq_);
    QueryPerformanceCounter(&qpc_last_);
    press_scale_anim_.Snap(1.0f);
    appbar_anim_.Snap(0.0f);
    flyout_anim_.Snap(0.0f);
    inline_reply_anim_.Snap(0.0f);
    toast_anim_.Snap(0.0f);
}

MetroApp::~MetroApp() {
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
    DiscardDeviceResources();
    SafeRelease(tf_brand_);
    SafeRelease(tf_page_title_);
    SafeRelease(tf_section_);
    SafeRelease(tf_nav_);
    SafeRelease(tf_nav_small_);
    SafeRelease(tf_sender_);
    SafeRelease(tf_sender_b_);
    SafeRelease(tf_subject_);
    SafeRelease(tf_snippet_);
    SafeRelease(tf_caption_);
    SafeRelease(tf_reading_h_);
    SafeRelease(tf_avatar_);
    SafeRelease(tf_btn_center_);
    SafeRelease(tf_icon_);
    SafeRelease(tf_appbar_lbl_);
    SafeRelease(dwrite_);
    SafeRelease(d2d_factory_);
    if (edit_font_) DeleteObject(edit_font_);
    if (edit_subj_font_) DeleteObject(edit_subj_font_);
    if (edit_bg_brush_) DeleteObject(edit_bg_brush_);
}

bool MetroApp::CreateDeviceIndependentResources() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dwrite_)))) return false;

    auto make_tf = [&](const wchar_t* family, DWRITE_FONT_WEIGHT w, float size, IDWriteTextFormat** out, bool nowrap = true) {
        if (FAILED(dwrite_->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", out))) {
            dwrite_->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", out);
        }
        if (*out) {
            (*out)->SetWordWrapping(nowrap ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
            if (nowrap) {
                DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                IDWriteInlineObject* ellipsis = nullptr;
                if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(*out, &ellipsis))) {
                    (*out)->SetTrimming(&trim, ellipsis);
                    ellipsis->Release();
                }
            }
        }
    };

    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.5f, &tf_brand_);
    make_tf(L"Segoe UI Light", DWRITE_FONT_WEIGHT_LIGHT, 28.0f, &tf_page_title_);
    make_tf(L"Segoe UI Semilight", DWRITE_FONT_WEIGHT_SEMI_LIGHT, 20.0f, &tf_section_);
    make_tf(L"Segoe UI Semilight", DWRITE_FONT_WEIGHT_SEMI_LIGHT, 15.5f, &tf_nav_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 13.0f, &tf_nav_small_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 14.0f, &tf_sender_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f, &tf_sender_b_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 13.5f, &tf_subject_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 12.0f, &tf_snippet_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 11.5f, &tf_caption_);
    make_tf(L"Segoe UI Light", DWRITE_FONT_WEIGHT_LIGHT, 26.0f, &tf_reading_h_, false);
    make_tf(L"Segoe UI Semilight", DWRITE_FONT_WEIGHT_SEMI_LIGHT, 19.0f, &tf_avatar_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5f, &tf_btn_center_);
    make_tf(L"Segoe UI Symbol", DWRITE_FONT_WEIGHT_NORMAL, 16.0f, &tf_icon_);
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 11.0f, &tf_appbar_lbl_);

    if (tf_avatar_) {
        tf_avatar_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tf_avatar_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (tf_btn_center_) {
        tf_btn_center_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tf_btn_center_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    if (tf_icon_) {
        tf_icon_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tf_icon_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (tf_appbar_lbl_) {
        tf_appbar_lbl_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    html_canvas_.SetDWriteFactory(dwrite_);
    preview_canvas_.SetDWriteFactory(dwrite_);
    return true;
}

bool MetroApp::CreateDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        static_cast<UINT32>(std::max<LONG>(1, rc.right - rc.left)),
        static_cast<UINT32>(std::max<LONG>(1, rc.bottom - rc.top))
    );
    D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties();
    rtp.dpiX = 96.0f * dpi_scale_;
    rtp.dpiY = 96.0f * dpi_scale_;

    HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
        rtp,
        D2D1::HwndRenderTargetProperties(hwnd_, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &rt_
    );
    if (FAILED(hr) || !rt_) return false;
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    hr = rt_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_);
    return SUCCEEDED(hr);
}

void MetroApp::DiscardDeviceResources() {
    SafeRelease(brush_);
    SafeRelease(rt_);
}

void MetroApp::UpdateDpiScale() {
    UINT dpi = 96;
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 && hwnd_) {
        using GetDpiFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn) {
            dpi = fn(hwnd_);
        }
    }
    if (dpi == 96) {
        HDC hdc = GetDC(hwnd_);
        if (hdc) {
            dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
            ReleaseDC(hwnd_, hdc);
        }
    }
    dpi_scale_ = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
    if (rt_) {
        rt_->SetDpi(96.0f * dpi_scale_, 96.0f * dpi_scale_);
    }
}

void MetroApp::UpdateEditBrush() {
    if (edit_bg_brush_) {
        DeleteObject(edit_bg_brush_);
        edit_bg_brush_ = nullptr;
    }
    auto pal = BuildPalette(accent_idx_, dark_mode_);
    edit_bg_brush_ = CreateSolidBrush(pal.edit_bg_rgb);
    HWND edits[] = {
        edit_search_, edit_compose_to_, edit_compose_subj_, edit_compose_body_,
        edit_inline_reply_, edit_acc_email_, edit_acc_pass_, edit_acc_imap_, edit_acc_smtp_
    };
    for (HWND e : edits) {
        if (e) InvalidateRect(e, nullptr, TRUE);
    }
}

void MetroApp::CreateNativeControls() {
    int f_px = static_cast<int>(std::round(15.0f * dpi_scale_));
    int s_px = static_cast<int>(std::round(20.0f * dpi_scale_));
    edit_font_ = CreateFontW(-f_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    edit_subj_font_ = CreateFontW(-s_px, 0, 0, 0, FW_LIGHT, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Light");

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

    edit_search_       = make_edit(kEditSearchId, 0, edit_font_, L"Search mail (Ctrl+F)", true);
    edit_compose_to_   = make_edit(kEditComposeToId, 0, edit_font_, L"recipient@example.com", false);
    edit_compose_subj_ = make_edit(kEditComposeSubjId, 0, edit_subj_font_, L"Add a subject", false);
    edit_compose_body_ = make_edit(kEditComposeBodyId, ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL, edit_font_, nullptr, false);
    edit_inline_reply_ = make_edit(kEditInlineReplyId, ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL, edit_font_, nullptr, false);

    edit_acc_email_ = make_edit(kEditAccEmailId, 0, edit_font_, L"you@example.com", false);
    edit_acc_pass_  = make_edit(kEditAccPassId, ES_PASSWORD, edit_font_, L"App password", false);
    edit_acc_imap_  = make_edit(kEditAccImapId, 0, edit_font_, L"imap.example.com", false);
    edit_acc_smtp_  = make_edit(kEditAccSmtpId, 0, edit_font_, L"smtp.example.com", false);

    UpdateEditBrush();
}

void MetroApp::LayoutNativeControls() {
    auto place = [&](HWND h, float x, float y, float w, float h_dip, bool visible) {
        if (!h) return;
        if (!visible || w < 4.0f || h_dip < 4.0f) {
            ShowWindow(h, SW_HIDE);
            return;
        }
        int px = static_cast<int>(std::round(x * dpi_scale_));
        int py = static_cast<int>(std::round(y * dpi_scale_));
        int pw = static_cast<int>(std::round(w * dpi_scale_));
        int ph = static_cast<int>(std::round(h_dip * dpi_scale_));
        MoveWindow(h, px, py, pw, ph, TRUE);
        if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);
    };

    // Search box in Message List pane (hide when flyout covers it)
    float list_x = nav_width_;
    place(edit_search_, list_x + 22.0f, kTopChromeH + 92.0f, list_width_ - 44.0f, 24.0f, true);

    // Full-pane Compose controls (dedicated From row above To/Subject so toolbar never overlaps!)
    float rx = nav_width_ + list_width_ + 1.0f;
    float rw = std::max(200.0f, client_w_ - rx);
    bool show_compose_inputs = compose_open_ && !flyout_open_;
    place(edit_compose_to_,   rx + 84.0f, kTopChromeH + 106.0f, rw - 116.0f, 24.0f, show_compose_inputs);
    place(edit_compose_subj_, rx + 28.0f, kTopChromeH + 144.0f, rw - 56.0f, 30.0f, show_compose_inputs);
    float body_h = std::max(80.0f, client_h_ - (kTopChromeH + 200.0f) - (appbar_open_ ? kAppBarH + 12.0f : 28.0f));
    place(edit_compose_body_, rx + 30.0f, kTopChromeH + 194.0f, rw - 60.0f, body_h, show_compose_inputs && !compose_preview_);

    // Inline reply box inside Reading Mode
    bool show_inline = !compose_open_ && inline_reply_open_ && !flyout_open_ && inline_reply_anim_.value > 0.85f;
    place(edit_inline_reply_, rx + 36.0f, kTopChromeH + 206.0f, rw - 72.0f, 92.0f, show_inline);

    // Settings Charm Flyout Add-Account fields (shown once flyout settles)
    bool show_flyout_inputs = flyout_open_ && flyout_add_mode_ && flyout_anim_.value > 0.96f;
    float fx = client_w_ - kFlyoutW * flyout_anim_.value;
    float fy = kTopChromeH + 344.0f;
    place(edit_acc_email_, fx + 28.0f, fy + 22.0f,  kFlyoutW - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_pass_,  fx + 28.0f, fy + 74.0f,  kFlyoutW - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_imap_,  fx + 28.0f, fy + 126.0f, kFlyoutW - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_smtp_,  fx + 28.0f, fy + 178.0f, kFlyoutW - 56.0f, 24.0f, show_flyout_inputs);
}

bool MetroApp::Initialize(HINSTANCE hinst, int show_cmd) {
    hinst_ = hinst;
    LoadSettingsFromRegistry();
    dark_switch_anim_.Snap(dark_mode_ ? 1.0f : 0.0f);

    if (!CreateDeviceIndependentResources()) return false;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = &MetroApp::StaticWndProc;
    wc.hInstance = hinst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"BurnMailMetroWindowClass";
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
    // Resize window cleanly to 1280x820 DIPs on HiDPI displays and force immersive frame recalculation
    int init_w = static_cast<int>(std::round(1280.0f * dpi_scale_));
    int init_h = static_cast<int>(std::round(820.0f * dpi_scale_));
    MARGINS d_margins{ 0, 0, 1, 0 };
    DwmExtendFrameIntoClientArea(hwnd_, &d_margins);

    // Disable Windows 11 automatic rounded corners so Metro keeps crisp authentic 0px square corners!
    DWORD corner_pref = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));

    SetWindowPos(hwnd_, nullptr, 0, 0, init_w, init_h, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
    CreateNativeControls();

    // Load shared multi-account credentials from Windows Credential Manager
    accounts_ = LoadAccountsFromVault();
    bool direct = !accounts_.empty() && accounts_.front().direct_proxy;
    EnsureClientOpen(direct);
    for (const auto& acc : accounts_) {
        RegisterAccountInCore(acc);
    }
    RebuildNavItems();

    // Play signature Windows 8 Metro entrance animation on launch!
    launch_anim_.Restart(0.0f, 1.0f, 0.48f);
    list_enter_anim_.Restart(0.0f, 1.0f, 0.45f);
    EnsureAnimTimer();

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
        if (messages_.empty()) {
            SyncCurrentViewAsync();
        }
    } else {
        ShowToast(L"Welcome to BurnMail Metro", L"Open Settings on the right to add a mail account.");
    }
    return true;
}

int MetroApp::Run() {
    auto dispatch_one = [&](MSG& msg) {
        if (msg.message == WM_KEYDOWN) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool alt  = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (ctrl && (msg.wParam == 'N' || msg.wParam == 'F' || msg.wParam == 'R' || msg.wParam == 'Q' || msg.wParam == VK_RETURN)) {
                OnKeyDown(msg.wParam);
                return;
            }
            if (msg.wParam == VK_F5 || msg.wParam == VK_ESCAPE || (alt && msg.wParam == 'A')) {
                OnKeyDown(msg.wParam);
                return;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    };

    MSG msg{};
    for (;;) {
        if (anim_timer_on_) {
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
            // Lock 1:1 to DWM monitor VSync (60/120/144/165/240Hz butter-smooth zero frame drops!)
            DwmFlush();
        } else {
            BOOL r = GetMessageW(&msg, nullptr, 0, 0);
            if (r <= 0) return static_cast<int>(msg.wParam);
            dispatch_one(msg);
        }
    }
}

void MetroApp::PostUiTask(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        ui_tasks_.push_back(std::move(fn));
    }
    if (hwnd_) PostMessageW(hwnd_, WM_APP_UITASK, 0, 0);
}

void MetroApp::DrainUiTasks() {
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        batch.swap(ui_tasks_);
    }
    for (auto& fn : batch) {
        if (fn) fn();
    }
}

void MetroApp::EnsureAnimTimer() {
    if (!anim_timer_on_) {
        QueryPerformanceCounter(&qpc_last_);
        anim_timer_on_ = true;
    }
}

bool MetroApp::IsAnimating() const {
    return launch_anim_.IsRunning()
        || nav_sel_y_anim_.IsRunning()
        || list_enter_anim_.IsRunning()
        || reading_enter_anim_.IsRunning()
        || appbar_anim_.IsRunning()
        || flyout_anim_.IsRunning()
        || dark_switch_anim_.IsRunning()
        || inline_reply_anim_.IsRunning()
        || press_scale_anim_.IsRunning()
        || toast_anim_.IsRunning()
        || syncing_
        || toast_hold_sec_ > 0.0f
        || std::fabs(nav_scroll_.target - nav_scroll_.pos) >= 0.35f
        || std::fabs(list_scroll_.target - list_scroll_.pos) >= 0.35f
        || std::fabs(reading_scroll_.target - reading_scroll_.pos) >= 0.35f;
}

void MetroApp::TickAnimations(float dt) {
    dt = std::clamp(dt, 0.0005f, 0.05f);
    bool was_flyout_running = flyout_anim_.IsRunning();
    bool was_inline_running = inline_reply_anim_.IsRunning();
    bool was_appbar_running = appbar_anim_.IsRunning();

    bool keep_running = false;
    keep_running |= launch_anim_.Update(dt);
    keep_running |= nav_sel_y_anim_.Update(dt);
    keep_running |= list_enter_anim_.Update(dt);
    keep_running |= reading_enter_anim_.Update(dt);
    keep_running |= appbar_anim_.Update(dt);
    keep_running |= flyout_anim_.Update(dt);
    keep_running |= dark_switch_anim_.Update(dt);
    keep_running |= inline_reply_anim_.Update(dt);
    keep_running |= press_scale_anim_.Update(dt);
    keep_running |= toast_anim_.Update(dt);

    keep_running |= nav_scroll_.Update(dt);
    keep_running |= list_scroll_.Update(dt);
    keep_running |= reading_scroll_.Update(dt);

    if (syncing_) {
        sync_dot_time_ += dt;
        keep_running = true;
    }

    if (toast_hold_sec_ > 0.0f) {
        toast_hold_sec_ -= dt;
        if (toast_hold_sec_ <= 0.0f) {
            toast_anim_.AnimateTo(0.0f, 0.28f);
        }
        keep_running = true;
    }

    // Only touch native Win32 child HWNDs ONCE when an overlay animation finishes (never per-frame!)
    if ((was_flyout_running && !flyout_anim_.IsRunning())
        || (was_inline_running && !inline_reply_anim_.IsRunning())
        || (was_appbar_running && !appbar_anim_.IsRunning())) {
        LayoutNativeControls();
    }

    if (!keep_running) {
        anim_timer_on_ = false;
    }
}

LRESULT CALLBACK MetroApp::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MetroApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = static_cast<MetroApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<MetroApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (app) return app->HandleMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MetroApp::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCACTIVATE:
            // Never let DefWindowProc paint the legacy classic Win32 title bar on focus change!
            return TRUE;

        case WM_NCPAINT:
            return 0;

        case WM_NCCALCSIZE:
            if (wp == TRUE) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                if (IsZoomed(hwnd_)) {
                    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{ sizeof(mi) };
                    if (GetMonitorInfoW(mon, &mi)) {
                        params->rgrc[0] = mi.rcWork;
                    }
                }
                return 0;
            }
            break;

        case WM_NCHITTEST:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            int bw = static_cast<int>(std::round(6.0f * dpi_scale_));
            if (!IsZoomed(hwnd_)) {
                bool left   = pt.x < wr.left + bw;
                bool right  = pt.x >= wr.right - bw;
                bool top    = pt.y < wr.top + bw;
                bool bottom = pt.y >= wr.bottom - bw;
                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }
            ScreenToClient(hwnd_, &pt);
            float lx = static_cast<float>(pt.x) / dpi_scale_;
            float ly = static_cast<float>(pt.y) / dpi_scale_;
            if (ly < kTopChromeH && lx < client_w_ - 138.0f) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                if (drag_nav_split_ || drag_list_split_
                    || (std::fabs(mouse_x_ - nav_width_) <= 5.0f && mouse_y_ >= kTopChromeH)
                    || (std::fabs(mouse_x_ - (nav_width_ + list_width_)) <= 5.0f && mouse_y_ >= kTopChromeH)) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_SIZE:
        {
            UINT w = LOWORD(lp);
            UINT h = HIWORD(lp);
            client_w_ = static_cast<float>(w) / dpi_scale_;
            client_h_ = static_cast<float>(h) / dpi_scale_;
            if (rt_ && w > 0 && h > 0) {
                rt_->Resize(D2D1::SizeU(w, h));
            }
            LayoutNativeControls();
            if (!drag_nav_split_ && !drag_list_split_) {
                float rw = std::max(260.0f, client_w_ - nav_width_ - list_width_ - 64.0f);
                if (html_canvas_.HasDocument()) html_canvas_.Layout(rw);
                if (compose_open_ && compose_preview_ && preview_canvas_.HasDocument()) preview_canvas_.Layout(rw);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_DPICHANGED:
            UpdateDpiScale();
            if (auto* suggested = reinterpret_cast<RECT*>(lp)) {
                SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                    suggested->right - suggested->left, suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = reinterpret_cast<HDC>(wp);
            auto pal = BuildPalette(accent_idx_, dark_mode_);
            SetTextColor(hdc, pal.edit_fg_rgb);
            SetBkColor(hdc, pal.edit_bg_rgb);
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
            if (wp == kAnimTimerId) {
                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                float dt = static_cast<float>(now.QuadPart - qpc_last_.QuadPart) / static_cast<float>(qpc_freq_.QuadPart);
                qpc_last_ = now;
                TickAnimations(dt);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_APP_UITASK:
            DrainUiTasks();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE:
            OnMouseMove(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_,
                        static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;

        case WM_LBUTTONDOWN:
            OnLButtonDown(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_,
                          static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUp(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_,
                        static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;

        case WM_LBUTTONDBLCLK:
            OnLButtonDblClk(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_,
                            static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;

        case WM_RBUTTONUP:
            OnRButtonUp(static_cast<float>(GET_X_LPARAM(lp)) / dpi_scale_,
                        static_cast<float>(GET_Y_LPARAM(lp)) / dpi_scale_);
            return 0;

        case WM_MOUSEWHEEL:
        {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd_, &pt);
            OnMouseWheel(static_cast<float>(pt.x) / dpi_scale_,
                         static_cast<float>(pt.y) / dpi_scale_,
                         GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            Render();
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_DESTROY:
            SaveSettingsToRegistry();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void MetroApp::Render() {
    if (!CreateDeviceResources()) return;

    rt_->BeginDraw();
    auto pal = BuildPalette(accent_idx_, dark_mode_);
    rt_->Clear(pal.reading_bg);

    float W = client_w_;
    float H = client_h_;

    DrawNavRail(pal, H);
    DrawMessageList(pal, nav_width_, list_width_, H);
    DrawReadingOrComposePane(pal, nav_width_ + list_width_ + 1.0f, std::max(100.0f, W - nav_width_ - list_width_ - 1.0f), H);
    DrawTopChrome(pal, W);

    // Subtle bottom "•••" Metro AppBar peek strip
    peek_bar_rect_ = D2D1::RectF(W * 0.5f - 48.0f, H - 16.0f, W * 0.5f + 48.0f, H);
    if (appbar_anim_.value < 0.05f && !flyout_open_) {
        bool hover_peek = PtIn(peek_bar_rect_, mouse_x_, mouse_y_);
        brush_->SetColor(hover_peek ? pal.accent : D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, 0.35f));
        rt_->FillRectangle(D2D1::RectF(W * 0.5f - 30.0f, H - 5.0f, W * 0.5f + 30.0f, H - 2.0f), brush_);
    }

    if (appbar_anim_.value > 0.005f) {
        DrawBottomAppBar(pal, W, H);
    }
    if (flyout_anim_.value > 0.005f) {
        DrawSettingsFlyout(pal, W, H);
    }
    if (toast_anim_.value > 0.005f) {
        DrawToast(pal, W);
    }

    // Crisp 1px Windows 8 Metro accent border around the whole window
    if (!IsZoomed(hwnd_)) {
        brush_->SetColor(pal.window_border);
        rt_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, W - 0.5f, H - 0.5f), brush_, 1.0f);
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }
}

void MetroApp::DrawTopChrome(const MetroPalette& pal, float W) {
    // Seamless immersive top drag strip matching each column's Metro surface
    brush_->SetColor(pal.nav_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, nav_width_, kTopChromeH), brush_);

    brush_->SetColor(pal.list_bg);
    rt_->FillRectangle(D2D1::RectF(nav_width_, 0.0f, nav_width_ + list_width_, kTopChromeH), brush_);

    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(nav_width_ + list_width_, 0.0f, W, kTopChromeH), brush_);

    // Subtle divider continuing cleanly to the top edge
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(nav_width_ + list_width_, 0.0f, nav_width_ + list_width_ + 1.0f, kTopChromeH), brush_);

    // Status text over list column
    brush_->SetColor(pal.text_muted);
    rt_->DrawTextW(status_text_.c_str(), static_cast<UINT32>(status_text_.size()), tf_caption_,
        D2D1::RectF(nav_width_ + 18.0f, 8.0f, nav_width_ + list_width_ - 12.0f, kTopChromeH), brush_);

    // Sharp 0px Windows 8.1 Caption Buttons drawn with razor-sharp centered Direct2D vector strokes
    float bw = 46.0f;
    cap_close_rect_ = D2D1::RectF(W - bw, 0.0f, W, kTopChromeH);
    cap_max_rect_   = D2D1::RectF(W - bw * 2.0f, 0.0f, W - bw, kTopChromeH);
    cap_min_rect_   = D2D1::RectF(W - bw * 3.0f, 0.0f, W - bw * 2.0f, kTopChromeH);

    // Minimize
    if (hover_cap_btn_ == 0) {
        brush_->SetColor(pal.list_hover);
        rt_->FillRectangle(cap_min_rect_, brush_);
    }
    {
        float cx = (cap_min_rect_.left + cap_min_rect_.right) * 0.5f;
        float cy = (cap_min_rect_.top + cap_min_rect_.bottom) * 0.5f;
        brush_->SetColor(pal.text_primary);
        rt_->DrawLine(D2D1::Point2F(cx - 5.0f, cy), D2D1::Point2F(cx + 5.0f, cy), brush_, 1.2f);
    }

    // Maximize / Restore
    if (hover_cap_btn_ == 1) {
        brush_->SetColor(pal.list_hover);
        rt_->FillRectangle(cap_max_rect_, brush_);
    }
    {
        float cx = (cap_max_rect_.left + cap_max_rect_.right) * 0.5f;
        float cy = (cap_max_rect_.top + cap_max_rect_.bottom) * 0.5f;
        brush_->SetColor(pal.text_primary);
        if (IsZoomed(hwnd_)) {
            rt_->DrawRectangle(D2D1::RectF(cx - 5.0f, cy - 3.0f, cx + 3.0f, cy + 5.0f), brush_, 1.1f);
            rt_->DrawLine(D2D1::Point2F(cx - 2.5f, cy - 5.0f), D2D1::Point2F(cx + 5.0f, cy - 5.0f), brush_, 1.1f);
            rt_->DrawLine(D2D1::Point2F(cx + 5.0f, cy - 5.0f), D2D1::Point2F(cx + 5.0f, cy + 2.5f), brush_, 1.1f);
        } else {
            rt_->DrawRectangle(D2D1::RectF(cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f), brush_, 1.1f);
        }
    }

    // Close
    if (hover_cap_btn_ == 2) {
        brush_->SetColor(HexColor(0xE81123));
        rt_->FillRectangle(cap_close_rect_, brush_);
    }
    {
        float cx = (cap_close_rect_.left + cap_close_rect_.right) * 0.5f;
        float cy = (cap_close_rect_.top + cap_close_rect_.bottom) * 0.5f;
        brush_->SetColor(hover_cap_btn_ == 2 ? HexColor(0xFFFFFF) : pal.text_primary);
        rt_->DrawLine(D2D1::Point2F(cx - 5.0f, cy - 5.0f), D2D1::Point2F(cx + 5.0f, cy + 5.0f), brush_, 1.25f);
        rt_->DrawLine(D2D1::Point2F(cx + 5.0f, cy - 5.0f), D2D1::Point2F(cx - 5.0f, cy + 5.0f), brush_, 1.25f);
    }
}

void MetroApp::DrawNavRail(const MetroPalette& pal, float H) {
    float slide = (1.0f - launch_anim_.value) * -28.0f;
    float alpha = launch_anim_.value;

    brush_->SetColor(pal.nav_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, nav_width_, H), brush_);

    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, kTopChromeH, nav_width_, H), D2D1_ANTIALIAS_MODE_ALIASED);

    // Big iconic Segoe UI Light header ("BurnMail") + circular "+" compose icon button
    brush_->SetColor(D2D1::ColorF(pal.nav_text.r, pal.nav_text.g, pal.nav_text.b, alpha));
    rt_->DrawTextW(L"BurnMail", 8, tf_page_title_, D2D1::RectF(18.0f + slide, kTopChromeH + 8.0f, nav_width_ - 58.0f, kTopChromeH + 52.0f), brush_);

    nav_new_btn_rect_ = D2D1::RectF(nav_width_ - 52.0f, kTopChromeH + 12.0f, nav_width_ - 16.0f, kTopChromeH + 48.0f);
    bool hov_new = PtIn(nav_new_btn_rect_, mouse_x_, mouse_y_);
    float cx = (nav_new_btn_rect_.left + nav_new_btn_rect_.right) * 0.5f;
    float cy = (nav_new_btn_rect_.top + nav_new_btn_rect_.bottom) * 0.5f;
    if (hov_new) {
        brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 17.0f, 17.0f), brush_);
    }
    brush_->SetColor(pal.nav_text);
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 16.0f, 16.0f), brush_, 1.75f);
    rt_->DrawLine(D2D1::Point2F(cx - 6.0f, cy), D2D1::Point2F(cx + 6.0f, cy), brush_, 1.75f);
    rt_->DrawLine(D2D1::Point2F(cx, cy - 6.0f), D2D1::Point2F(cx, cy + 6.0f), brush_, 1.75f);

    // Scrollable folder tree with smoothly gliding Metro selection block & white accent bar
    float list_top = kTopChromeH + 64.0f;
    float footer_h = 84.0f;
    float list_bot = H - footer_h;
    float y = list_top - nav_scroll_.pos;

    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, list_top, nav_width_, list_bot), D2D1_ANTIALIAS_MODE_ALIASED);

    // Pass 1: compute rects and find selected item Y
    int selected_i = -1;
    for (size_t i = 0; i < nav_items_.size(); ++i) {
        auto& item = nav_items_[i];
        float row_h = item.is_account ? 36.0f : 38.0f;
        item.rect = D2D1::RectF(0.0f, y, nav_width_, y + row_h);

        bool selected = false;
        if (item.is_unified && active_nav_.is_unified) {
            selected = true;
        } else if (!item.is_unified && !active_nav_.is_unified && !item.is_account
                   && item.account_id == active_nav_.account_id && item.folder_id == active_nav_.folder_id) {
            selected = true;
        }
        if (selected) selected_i = static_cast<int>(i);
        y += row_h + (item.is_unified ? 10.0f : 0.0f);
    }

    // Draw smoothly gliding selection background + 4px pure white indicator bar!
    if (selected_i >= 0) {
        float target_rel_y = nav_items_[static_cast<size_t>(selected_i)].rect.top - list_top + nav_scroll_.pos;
        if (!nav_sel_anim_init_) {
            nav_sel_y_anim_.Snap(target_rel_y);
            nav_sel_anim_init_ = true;
        } else if (std::fabs(nav_sel_y_anim_.target - target_rel_y) > 0.5f) {
            nav_sel_y_anim_.AnimateTo(target_rel_y, 0.24f);
            EnsureAnimTimer();
        }
        float draw_y = list_top - nav_scroll_.pos + nav_sel_y_anim_.value;
        float sel_h = 38.0f;
        brush_->SetColor(pal.nav_selected);
        rt_->FillRectangle(D2D1::RectF(0.0f, draw_y, nav_width_, draw_y + sel_h), brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        rt_->FillRectangle(D2D1::RectF(0.0f, draw_y, 4.0f, draw_y + sel_h), brush_);
    }

    // Pass 2: draw hover background & item labels with press-down snap
    for (size_t i = 0; i < nav_items_.size(); ++i) {
        const auto& item = nav_items_[i];
        float row_h = item.rect.bottom - item.rect.top;
        bool hov = (static_cast<int>(i) == hover_nav_idx_ && static_cast<int>(i) != selected_i);
        bool pressed = (pressed_kind_ == 1 && pressed_idx_ == static_cast<int>(i));

        D2D1::Matrix3x2F old_xf;
        rt_->GetTransform(&old_xf);
        if (pressed) {
            float s = press_scale_anim_.value;
            D2D1_POINT_2F c = D2D1::Point2F(nav_width_ * 0.5f, item.rect.top + row_h * 0.5f);
            rt_->SetTransform(D2D1::Matrix3x2F::Scale(s, s, c));
        }

        if (hov) {
            brush_->SetColor(pal.nav_hover);
            rt_->FillRectangle(item.rect, brush_);
        }

        float pad_x = item.is_account ? 18.0f : (item.indent > 0 ? 32.0f : 18.0f);
        brush_->SetColor(item.is_account ? pal.nav_text_muted : pal.nav_text);
        IDWriteTextFormat* tf = item.is_account ? tf_nav_small_ : tf_nav_;
        rt_->DrawTextW(item.label.c_str(), static_cast<UINT32>(item.label.size()), tf,
            D2D1::RectF(pad_x + slide, item.rect.top + (item.is_account ? 9.0f : 8.0f), nav_width_ - 14.0f, item.rect.bottom), brush_);

        rt_->SetTransform(old_xf);
    }

    float total_nav_h = (y + nav_scroll_.pos) - list_top;
    nav_scroll_.Clamp(std::max(0.0f, total_nav_h - (list_bot - list_top)));
    rt_->PopAxisAlignedClip();

    // Bottom Navigation Rail Actions: "Settings" & clean "•••"
    brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
    rt_->FillRectangle(D2D1::RectF(16.0f, H - footer_h, nav_width_ - 16.0f, H - footer_h + 1.0f), brush_);

    nav_settings_rect_ = D2D1::RectF(0.0f, H - 78.0f, nav_width_, H - 40.0f);
    nav_appbar_rect_   = D2D1::RectF(0.0f, H - 40.0f, nav_width_, H - 2.0f);

    if (PtIn(nav_settings_rect_, mouse_x_, mouse_y_)) {
        brush_->SetColor(pal.nav_hover);
        rt_->FillRectangle(nav_settings_rect_, brush_);
    }
    brush_->SetColor(pal.nav_text);
    rt_->DrawTextW(L"Settings", 8, tf_nav_,
        D2D1::RectF(18.0f, nav_settings_rect_.top + 8.0f, nav_width_ - 12.0f, nav_settings_rect_.bottom), brush_);

    if (PtIn(nav_appbar_rect_, mouse_x_, mouse_y_)) {
        brush_->SetColor(pal.nav_hover);
        rt_->FillRectangle(nav_appbar_rect_, brush_);
    }
    brush_->SetColor(pal.nav_text_muted);
    DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::Ellipsis, 30.0f, (nav_appbar_rect_.top + nav_appbar_rect_.bottom) * 0.5f, 18.0f);

    rt_->PopAxisAlignedClip();
}

void MetroApp::DrawMetroSyncDots(const MetroPalette& pal, float x, float y, float width) {
    // Authentic Windows 8 5 chasing progress dots (fast enter -> slow cruise across center -> fast exit)
    brush_->SetColor(pal.accent);
    constexpr int kDots = 5;
    constexpr float kPeriod = 2.4f;
    for (int i = 0; i < kDots; ++i) {
        float phase = std::fmod(sync_dot_time_ - i * 0.16f, kPeriod);
        if (phase < 0.0f) phase += kPeriod;
        float u = phase / kPeriod;
        if (u > 0.82f) continue;
        float t = u / 0.82f;
        // S-curve inverted: fast at ends, slow in middle!
        float s = 2.0f * t - 1.0f; // -1..1
        float pos = 0.5f + 0.5f * (0.28f * s + 0.72f * s * s * s);
        float alpha = 1.0f;
        if (t < 0.1f) alpha = t / 0.1f;
        else if (t > 0.9f) alpha = (1.0f - t) / 0.1f;
        brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, alpha));
        float dx = x + pos * width;
        rt_->FillRectangle(D2D1::RectF(dx - 2.0f, y, dx + 2.0f, y + 4.0f), brush_);
    }
}

void MetroApp::DrawMessageList(const MetroPalette& pal, float list_x, float list_w, float H) {
    brush_->SetColor(pal.list_bg);
    rt_->FillRectangle(D2D1::RectF(list_x, kTopChromeH, list_x + list_w, H), brush_);

    // Right 1px divider
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(list_x + list_w, kTopChromeH, list_x + list_w + 1.0f, H), brush_);

    // Iconic Windows 8 Sync Chasing Dots
    if (syncing_) {
        DrawMetroSyncDots(pal, list_x + 8.0f, kTopChromeH + 2.0f, list_w - 16.0f);
    }

    // Folder title in giant Segoe UI Light + Sync icon button
    std::wstring title = active_nav_.label;
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), tf_page_title_,
        D2D1::RectF(list_x + 18.0f, kTopChromeH + 10.0f, list_x + list_w - 52.0f, kTopChromeH + 54.0f), brush_);

    sync_btn_rect_ = D2D1::RectF(list_x + list_w - 48.0f, kTopChromeH + 16.0f, list_x + list_w - 16.0f, kTopChromeH + 48.0f);
    bool hov_sync = PtIn(sync_btn_rect_, mouse_x_, mouse_y_);
    if (hov_sync) {
        brush_->SetColor(pal.list_hover);
        rt_->FillRectangle(sync_btn_rect_, brush_);
    }
    brush_->SetColor(hov_sync ? pal.accent : pal.text_secondary);
    DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::Sync,
        (sync_btn_rect_.left + sync_btn_rect_.right) * 0.5f,
        (sync_btn_rect_.top + sync_btn_rect_.bottom) * 0.5f, 16.0f, 1.7f);

    // Metro Pivot Filter Header: "All   Unread   Flagged"
    const wchar_t* filter_labels[3] = { L"All", L"Unread", L"Flagged" };
    float fx = list_x + 18.0f;
    float fy = kTopChromeH + 56.0f;
    for (int i = 0; i < 3; ++i) {
        float fw = (i == 0) ? 34.0f : (i == 1 ? 64.0f : 68.0f);
        filter_rects_[i] = D2D1::RectF(fx, fy, fx + fw, fy + 26.0f);
        bool active = (static_cast<int>(filter_) == i);
        brush_->SetColor(active ? pal.accent : pal.text_muted);
        rt_->DrawTextW(filter_labels[i], static_cast<UINT32>(wcslen(filter_labels[i])),
            active ? tf_sender_b_ : tf_sender_, filter_rects_[i], brush_);
        fx += fw + 10.0f;
    }

    // Crisp 2px Metro frame around native Win32 Search EDIT
    D2D1_RECT_F search_frame = D2D1::RectF(list_x + 18.0f, kTopChromeH + 88.0f, list_x + list_w - 18.0f, kTopChromeH + 120.0f);
    brush_->SetColor(pal.input_bg);
    rt_->FillRectangle(search_frame, brush_);
    brush_->SetColor(GetFocus() == edit_search_ ? pal.accent : pal.input_border);
    rt_->DrawRectangle(search_frame, brush_, 2.0f);

    // Scrollable message rows with STAGGERED Windows 8 enterContent glide-in!
    float items_top = kTopChromeH + 132.0f;
    rt_->PushAxisAlignedClip(D2D1::RectF(list_x, items_top, list_x + list_w, H), D2D1_ANTIALIAS_MODE_ALIASED);

    if (messages_.empty()) {
        brush_->SetColor(pal.text_muted);
        const wchar_t* empty_txt = accounts_.empty() ? L"No account connected yet" : L"No messages in this folder";
        rt_->DrawTextW(empty_txt, static_cast<UINT32>(wcslen(empty_txt)), tf_section_,
            D2D1::RectF(list_x + 20.0f, items_top + 48.0f, list_x + list_w - 20.0f, items_top + 100.0f), brush_);
    }

    float base_t = list_enter_anim_.elapsed / std::max(0.01f, list_enter_anim_.duration);
    bool show_badge = active_nav_.is_unified && accounts_.size() > 1;

    for (size_t i = 0; i < messages_.size(); ++i) {
        float y = items_top + static_cast<float>(i) * kMsgRowH - list_scroll_.pos;
        if (y + kMsgRowH < items_top || y > H) continue;

        // Per-item staggered Metro slide-in (+52px -> 0px)
        float stagger = std::min(static_cast<float>(i), 10.0f) * 0.045f;
        float item_p = EaseMetroOut(std::clamp((base_t - stagger) / std::max(0.15f, 1.0f - stagger), 0.0f, 1.0f));
        float dx = (1.0f - item_p) * 52.0f;

        const auto& m = messages_[i];
        bool unread   = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred  = (m.flags & BM_FLAG_FLAGGED) != 0;
        bool selected = has_active_msg_ && active_msg_.account_id == m.account_id
                        && active_msg_.folder_id == m.folder_id && active_msg_.uid == m.uid;
        bool hov      = (static_cast<int>(i) == hover_msg_idx_);
        bool pressed  = (pressed_kind_ == 2 && pressed_idx_ == static_cast<int>(i));

        D2D1_RECT_F row_r = D2D1::RectF(list_x + dx, y, list_x + list_w + dx, y + kMsgRowH);

        D2D1::Matrix3x2F old_xf;
        rt_->GetTransform(&old_xf);
        if (pressed) {
            float s = press_scale_anim_.value;
            D2D1_POINT_2F c = D2D1::Point2F(list_x + list_w * 0.5f, y + kMsgRowH * 0.5f);
            rt_->SetTransform(D2D1::Matrix3x2F::Scale(s, s, c));
        }

        if (selected) {
            brush_->SetColor(pal.list_selected);
            rt_->FillRectangle(row_r, brush_);
        } else if (hov) {
            brush_->SetColor(pal.list_hover);
            rt_->FillRectangle(row_r, brush_);
        }

        // Iconic Windows 8 4px solid accent unread strip on the left edge!
        if (unread) {
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p));
            rt_->FillRectangle(D2D1::RectF(row_r.left, row_r.top + 8.0f, row_r.left + 4.0f, row_r.bottom - 8.0f), brush_);
        }

        std::wstring sender = Utf8ToW(m.from_name.empty() ? m.from_email.c_str() : m.from_name.c_str());
        std::wstring date_s = FormatDateShort(m.date_ms);
        std::wstring subj   = Utf8ToW(m.subject.c_str());
        std::wstring snip   = Utf8ToW(m.snippet.c_str());

        brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, item_p));
        rt_->DrawTextW(sender.c_str(), static_cast<UINT32>(sender.size()), unread ? tf_sender_b_ : tf_sender_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 10.0f, row_r.right - 106.0f, row_r.top + 30.0f), brush_);

        if (starred) {
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p));
            DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::StarFilled, row_r.right - 96.0f, row_r.top + 19.0f, 11.0f);
        }

        brush_->SetColor(D2D1::ColorF(starred ? pal.accent.r : pal.text_muted.r,
                                      starred ? pal.accent.g : pal.text_muted.g,
                                      starred ? pal.accent.b : pal.text_muted.b, item_p));
        rt_->DrawTextW(date_s.c_str(), static_cast<UINT32>(date_s.size()), tf_caption_,
            D2D1::RectF(row_r.right - 84.0f, row_r.top + 12.0f, row_r.right - 12.0f, row_r.top + 28.0f), brush_);

        brush_->SetColor(unread
            ? D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p)
            : D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, item_p * 0.9f));
        rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), unread ? tf_sender_b_ : tf_subject_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 32.0f, row_r.right - 14.0f, row_r.top + 52.0f), brush_);

        brush_->SetColor(D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, item_p));
        rt_->DrawTextW(snip.c_str(), static_cast<UINT32>(snip.size()), tf_snippet_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 54.0f, row_r.right - 14.0f, row_r.top + 72.0f), brush_);

        if (show_badge) {
            std::wstring b = Utf8ToW(EmailForAccountId(m.account_id).c_str());
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p * 0.72f));
            rt_->DrawTextW(b.c_str(), static_cast<UINT32>(b.size()), tf_caption_,
                D2D1::RectF(row_r.left + 16.0f, row_r.top + 70.0f, row_r.right - 14.0f, row_r.top + 86.0f), brush_);
        }

        // Hairline Metro row separator
        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(row_r.left + 16.0f, row_r.bottom - 1.0f, row_r.right - 16.0f, row_r.bottom), brush_);

        rt_->SetTransform(old_xf);
    }

    float total_h = static_cast<float>(messages_.size()) * kMsgRowH + 24.0f;
    list_scroll_.Clamp(std::max(0.0f, total_h - (H - items_top)));
    rt_->PopAxisAlignedClip();
}

void MetroApp::DrawReadingOrComposePane(const MetroPalette& pal, float rx, float rw, float H) {
    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(rx, kTopChromeH, rx + rw, H), brush_);

    if (compose_open_) {
        float dx = (1.0f - reading_enter_anim_.value) * 44.0f;
        float a = reading_enter_anim_.value;

        // Sharp Metro Compose Action Bar (cleanly capitalized, centered text, zero overlap!)
        float bar_y = kTopChromeH + 12.0f;
        float bx = rx + 28.0f + dx;

        compose_send_rect_    = D2D1::RectF(bx, bar_y, bx + 86.0f,  bar_y + 34.0f); bx += 96.0f;
        compose_discard_rect_ = D2D1::RectF(bx, bar_y, bx + 88.0f,  bar_y + 34.0f); bx += 98.0f;
        compose_md_rect_      = D2D1::RectF(bx, bar_y, bx + 126.0f, bar_y + 34.0f); bx += 140.0f;
        compose_write_rect_   = D2D1::RectF(bx, bar_y, bx + 56.0f,  bar_y + 34.0f); bx += 64.0f;
        compose_preview_rect_ = D2D1::RectF(bx, bar_y, bx + 72.0f,  bar_y + 34.0f);

        auto draw_flat_btn = [&](const D2D1_RECT_F& r, const wchar_t* text, bool accent_fill, bool active) {
            bool hov = PtIn(r, mouse_x_, mouse_y_);
            if (accent_fill) {
                brush_->SetColor(hov ? pal.accent_hover : pal.accent);
                rt_->FillRectangle(r, brush_);
                brush_->SetColor(HexColor(0xFFFFFF, a));
            } else {
                brush_->SetColor(hov ? pal.list_hover : (active ? pal.list_selected : pal.list_bg));
                rt_->FillRectangle(r, brush_);
                if (active) {
                    brush_->SetColor(pal.accent);
                    rt_->DrawRectangle(r, brush_, 1.5f);
                }
                brush_->SetColor(pal.text_primary);
            }
            rt_->DrawTextW(text, static_cast<UINT32>(wcslen(text)), tf_btn_center_, r, brush_);
        };

        draw_flat_btn(compose_send_rect_, sending_ ? L"Sending..." : L"Send", true, false);
        draw_flat_btn(compose_discard_rect_, L"Discard", false, false);
        draw_flat_btn(compose_md_rect_, compose_markdown_ ? L"Markdown: On" : L"Markdown: Off", false, compose_markdown_);

        // Write / Preview Pivot tabs (centered vertically)
        brush_->SetColor(!compose_preview_ ? pal.accent : pal.text_muted);
        rt_->DrawTextW(L"Write", 5, tf_btn_center_, compose_write_rect_, brush_);
        if (!compose_preview_) {
            brush_->SetColor(pal.accent);
            rt_->FillRectangle(D2D1::RectF(compose_write_rect_.left + 4.0f, compose_write_rect_.bottom - 2.0f,
                                           compose_write_rect_.right - 4.0f, compose_write_rect_.bottom), brush_);
        }

        brush_->SetColor(compose_preview_ ? pal.accent : pal.text_muted);
        rt_->DrawTextW(L"Preview", 7, tf_btn_center_, compose_preview_rect_, brush_);
        if (compose_preview_) {
            brush_->SetColor(pal.accent);
            rt_->FillRectangle(D2D1::RectF(compose_preview_rect_.left + 4.0f, compose_preview_rect_.bottom - 2.0f,
                                           compose_preview_rect_.right - 4.0f, compose_preview_rect_.bottom), brush_);
        }

        // Dedicated From Row right below toolbar (never collides with Write/Preview!)
        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(rx + 28.0f, kTopChromeH + 56.0f, rx + rw - 28.0f, kTopChromeH + 57.0f), brush_);

        brush_->SetColor(pal.text_muted);
        rt_->DrawTextW(L"From", 4, tf_sender_, D2D1::RectF(rx + 28.0f, kTopChromeH + 66.0f, rx + 76.0f, kTopChromeH + 92.0f), brush_);
        if (!accounts_.empty()) {
            compose_from_rect_ = D2D1::RectF(rx + 84.0f, kTopChromeH + 62.0f, rx + rw - 28.0f, kTopChromeH + 92.0f);
            if (PtIn(compose_from_rect_, mouse_x_, mouse_y_) && accounts_.size() > 1) {
                brush_->SetColor(pal.list_hover);
                rt_->FillRectangle(compose_from_rect_, brush_);
            }
            std::wstring from_lbl = Utf8ToW(accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))].email.c_str());
            if (accounts_.size() > 1) from_lbl += L"  (click to switch)";
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(from_lbl.c_str(), static_cast<UINT32>(from_lbl.size()), tf_sender_,
                D2D1::RectF(compose_from_rect_.left + 2.0f, kTopChromeH + 66.0f, compose_from_rect_.right - 8.0f, kTopChromeH + 90.0f), brush_);
        }
        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(rx + 28.0f, kTopChromeH + 96.0f, rx + rw - 28.0f, kTopChromeH + 97.0f), brush_);

        // To & Subject Metro labels + crisp bottom dividers
        brush_->SetColor(pal.text_muted);
        rt_->DrawTextW(L"To", 2, tf_sender_, D2D1::RectF(rx + 28.0f, kTopChromeH + 106.0f, rx + 76.0f, kTopChromeH + 132.0f), brush_);
        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(rx + 28.0f, kTopChromeH + 136.0f, rx + rw - 28.0f, kTopChromeH + 137.0f), brush_);
        rt_->FillRectangle(D2D1::RectF(rx + 28.0f, kTopChromeH + 182.0f, rx + rw - 28.0f, kTopChromeH + 183.0f), brush_);

        if (compose_preview_) {
            D2D1_RECT_F prev_box = D2D1::RectF(rx + 28.0f, kTopChromeH + 194.0f, rx + rw - 28.0f, H - 28.0f);
            brush_->SetColor(pal.paper_bg);
            rt_->FillRectangle(prev_box, brush_);
            brush_->SetColor(pal.list_divider);
            rt_->DrawRectangle(prev_box, brush_, 1.0f);
            preview_canvas_.Draw(rt_, brush_, prev_box.left + 14.0f, prev_box.top + 10.0f,
                prev_box.left + 2.0f, prev_box.top + 2.0f, prev_box.right - 2.0f, prev_box.bottom - 2.0f,
                reading_scroll_.pos, a);
            reading_scroll_.Clamp(std::max(0.0f, preview_canvas_.ContentHeight() - (prev_box.bottom - prev_box.top) + 32.0f));
        }
        return;
    }

    // MODE A: Reading Pane — Left-aligned Metro command strip with crisp SVG-grade Direct2D vector icons!
    reading_cmd_buttons_.clear();
    bool seen = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;

    float cx = rx + 24.0f;
    float cy = kTopChromeH + 10.0f;
    auto add_cmd = [&](int id, MetroIconKind icon, const wchar_t* label, float w, bool en) {
        reading_cmd_buttons_.push_back({ id, D2D1::RectF(cx, cy, cx + w, cy + 32.0f), icon, label, en });
        cx += w + 6.0f;
    };
    add_cmd(kCmdReply,  MetroIconKind::Reply, L"Reply",  82.0f, has_active_msg_);
    add_cmd(kCmdRead,   seen ? MetroIconKind::MailClosed : MetroIconKind::MailOpen, seen ? L"Unread" : L"Read", 90.0f, has_active_msg_);
    add_cmd(kCmdStar,   starred ? MetroIconKind::StarFilled : MetroIconKind::StarOutline, starred ? L"Flagged" : L"Flag", 88.0f, has_active_msg_);
    add_cmd(kCmdAppBar, MetroIconKind::Ellipsis, L"", 40.0f, true);

    for (const auto& btn : reading_cmd_buttons_) {
        bool hov = (hover_cmd_id_ == btn.id && btn.enabled);
        if (hov) {
            brush_->SetColor(pal.list_hover);
            rt_->FillRectangle(btn.rect, brush_);
        }
        brush_->SetColor(!btn.enabled
            ? D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, 0.4f)
            : (hov ? pal.accent : pal.text_primary));
        float mid_y = (btn.rect.top + btn.rect.bottom) * 0.5f;
        if (btn.label.empty()) {
            // Pure icon button ("•••"): dead-center inside hover rectangle!
            float mid_x = (btn.rect.left + btn.rect.right) * 0.5f;
            DrawMetroIcon(d2d_factory_, rt_, brush_, btn.icon, mid_x, mid_y, 18.0f, 1.6f);
        } else {
            DrawMetroIcon(d2d_factory_, rt_, brush_, btn.icon, btn.rect.left + 16.0f, mid_y, 15.0f, 1.5f);
            rt_->DrawTextW(btn.label.c_str(), static_cast<UINT32>(btn.label.size()), tf_sender_,
                D2D1::RectF(btn.rect.left + 30.0f, btn.rect.top + 6.0f, btn.rect.right - 4.0f, btn.rect.bottom), brush_);
        }
    }

    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(rx, kTopChromeH + 50.0f, rx + rw, kTopChromeH + 51.0f), brush_);

    if (!has_active_msg_) {
        brush_->SetColor(pal.text_muted);
        rt_->DrawTextW(L"Select a message to read", 24, tf_page_title_,
            D2D1::RectF(rx + 36.0f, H * 0.40f, rx + rw - 36.0f, H * 0.40f + 48.0f), brush_);
        rt_->DrawTextW(L"Right-click anywhere for the App Bar  |  Ctrl+N to compose  |  F5 to sync", 72, tf_sender_,
            D2D1::RectF(rx + 38.0f, H * 0.40f + 54.0f, rx + rw - 36.0f, H * 0.40f + 86.0f), brush_);
        return;
    }

    // Animated Metro enterContent slide-in (+44px -> 0px)
    float dx = (1.0f - reading_enter_anim_.value) * 44.0f;
    float alpha = reading_enter_anim_.value;

    float content_x = rx + 32.0f + dx;
    float content_w = std::max(220.0f, rw - 64.0f);
    float y = kTopChromeH + 64.0f;

    // Subject (Segoe UI Light 26px)
    std::wstring subj = Utf8ToW(active_msg_.subject.c_str());
    brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, alpha));
    rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), tf_reading_h_,
        D2D1::RectF(content_x, y, content_x + content_w, y + 40.0f), brush_);
    y += 44.0f;

    // Sharp 0px Metro Monogram Tile (mathematically centered!) + Sender + Date
    D2D1_RECT_F tile = D2D1::RectF(content_x, y, content_x + 40.0f, y + 40.0f);
    brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, alpha));
    rt_->FillRectangle(tile, brush_);
    std::wstring init = InitialsFor(active_msg_.from_name.empty() ? active_msg_.from_email : active_msg_.from_name);
    brush_->SetColor(HexColor(0xFFFFFF, alpha));
    rt_->DrawTextW(init.c_str(), static_cast<UINT32>(init.size()), tf_avatar_, tile, brush_);

    std::wstring fname = Utf8ToW(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    std::wstring fmail = Utf8ToW(active_msg_.from_email.c_str());
    std::wstring fdate = FormatDateFull(active_msg_.date_ms);

    brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, alpha));
    rt_->DrawTextW(fname.c_str(), static_cast<UINT32>(fname.size()), tf_sender_b_,
        D2D1::RectF(content_x + 52.0f, y + 1.0f, content_x + content_w - 130.0f, y + 22.0f), brush_);

    brush_->SetColor(D2D1::ColorF(pal.text_secondary.r, pal.text_secondary.g, pal.text_secondary.b, alpha));
    rt_->DrawTextW(fmail.c_str(), static_cast<UINT32>(fmail.size()), tf_caption_,
        D2D1::RectF(content_x + 52.0f, y + 22.0f, content_x + content_w - 130.0f, y + 40.0f), brush_);

    brush_->SetColor(D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, alpha));
    rt_->DrawTextW(fdate.c_str(), static_cast<UINT32>(fdate.size()), tf_caption_,
        D2D1::RectF(content_x + content_w - 126.0f, y + 4.0f, content_x + content_w, y + 24.0f), brush_);

    y += 52.0f;

    // Smoothly expanding Inline Reply Card right above original email
    if (inline_reply_anim_.value > 0.01f) {
        float rh = 152.0f * inline_reply_anim_.value;
        D2D1_RECT_F card = D2D1::RectF(content_x, y, content_x + content_w, y + rh);
        brush_->SetColor(pal.list_bg);
        rt_->FillRectangle(card, brush_);
        brush_->SetColor(pal.accent);
        rt_->DrawRectangle(card, brush_, 2.0f);

        if (inline_reply_anim_.value > 0.5f) {
            std::wstring rt_lbl = L"Replying to " + fname + L" (Markdown enabled, Ctrl+Enter to send)";
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(rt_lbl.c_str(), static_cast<UINT32>(rt_lbl.size()), tf_caption_,
                D2D1::RectF(card.left + 12.0f, card.top + 8.0f, card.right - 180.0f, card.top + 28.0f), brush_);

            inline_send_rect_    = D2D1::RectF(card.right - 164.0f, card.top + 6.0f, card.right - 90.0f, card.top + 32.0f);
            inline_discard_rect_ = D2D1::RectF(card.right - 84.0f, card.top + 6.0f, card.right - 10.0f, card.top + 32.0f);

            brush_->SetColor(PtIn(inline_send_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
            rt_->FillRectangle(inline_send_rect_, brush_);
            brush_->SetColor(HexColor(0xFFFFFF));
            rt_->DrawTextW(L"Send", 4, tf_btn_center_, inline_send_rect_, brush_);

            brush_->SetColor(PtIn(inline_discard_rect_, mouse_x_, mouse_y_) ? pal.list_hover : pal.reading_bg);
            rt_->FillRectangle(inline_discard_rect_, brush_);
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(L"Discard", 7, tf_btn_center_, inline_discard_rect_, brush_);
        }
        y += rh + 12.0f;
    }

    // Direct2D litehtml reading surface
    html_area_rect_ = D2D1::RectF(content_x, y, content_x + content_w, H - 20.0f);
    brush_->SetColor(D2D1::ColorF(pal.paper_bg.r, pal.paper_bg.g, pal.paper_bg.b, alpha));
    rt_->FillRectangle(html_area_rect_, brush_);
    brush_->SetColor(pal.list_divider);
    rt_->DrawRectangle(html_area_rect_, brush_, 1.0f);

    html_canvas_.Draw(
        rt_, brush_,
        html_area_rect_.left + 16.0f,
        html_area_rect_.top + 14.0f,
        html_area_rect_.left + 1.0f,
        html_area_rect_.top + 1.0f,
        html_area_rect_.right - 1.0f,
        html_area_rect_.bottom - 1.0f,
        reading_scroll_.pos,
        alpha
    );

    reading_scroll_.Clamp(std::max(0.0f, html_canvas_.ContentHeight() - (html_area_rect_.bottom - html_area_rect_.top) + 32.0f));
}

void MetroApp::DrawBottomAppBar(const MetroPalette& pal, float W, float H) {
    float p = appbar_anim_.value;
    float top = H - kAppBarH * p;

    brush_->SetColor(pal.appbar_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, top, W, H), brush_);
    brush_->SetColor(pal.accent);
    rt_->FillRectangle(D2D1::RectF(0.0f, top, W, top + 2.0f), brush_);

    appbar_buttons_.clear();
    bool seen = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;

    float lx = 28.0f;
    auto push_btn = [&](int id, float x, MetroIconKind icon, const wchar_t* label, bool en) {
        appbar_buttons_.push_back({ id, D2D1::RectF(x, top + 12.0f, x + 76.0f, top + 78.0f), icon, label, en });
    };
    push_btn(kAppBarSync,  lx, MetroIconKind::Sync, L"Sync", true); lx += 84.0f;
    push_btn(kAppBarNew,   lx, MetroIconKind::Plus, L"New Mail", true); lx += 84.0f;
    push_btn(kAppBarReply, lx, MetroIconKind::Reply, L"Reply", has_active_msg_); lx += 84.0f;
    push_btn(kAppBarRead,  lx, seen ? MetroIconKind::MailClosed : MetroIconKind::MailOpen, seen ? L"Unread" : L"Read", has_active_msg_); lx += 84.0f;
    push_btn(kAppBarStar,  lx, starred ? MetroIconKind::StarFilled : MetroIconKind::StarOutline, starred ? L"Unflag" : L"Flag", has_active_msg_);

    push_btn(kAppBarTheme,    W - 180.0f, dark_mode_ ? MetroIconKind::Sun : MetroIconKind::Moon, dark_mode_ ? L"Light" : L"Dark", true);
    push_btn(kAppBarSettings, W - 96.0f,  MetroIconKind::Gear, L"Settings", true);

    for (const auto& b : appbar_buttons_) {
        bool hov = (hover_appbar_id_ == b.id && b.enabled);
        bool pressed = (pressed_kind_ == 3 && pressed_idx_ == b.id);
        float cx = (b.rect.left + b.rect.right) * 0.5f;
        float cy = b.rect.top + 22.0f;

        D2D1::Matrix3x2F old_xf;
        rt_->GetTransform(&old_xf);
        if (pressed) {
            float s = press_scale_anim_.value;
            rt_->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(cx, cy)));
        }

        float a = b.enabled ? 1.0f : 0.35f;
        if (hov) {
            brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f));
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 20.0f, 20.0f), brush_);
        }
        // Iconic Windows 8 40px white-ring circular AppBar button with dead-center vector icon!
        brush_->SetColor(D2D1::ColorF(pal.appbar_fg.r, pal.appbar_fg.g, pal.appbar_fg.b, a));
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 19.5f, 19.5f), brush_, 1.8f);
        DrawMetroIcon(d2d_factory_, rt_, brush_, b.icon, cx, cy, 18.0f, 1.8f);
        rt_->DrawTextW(b.label.c_str(), static_cast<UINT32>(b.label.size()), tf_appbar_lbl_,
            D2D1::RectF(b.rect.left, cy + 25.0f, b.rect.right, b.rect.bottom), brush_);

        rt_->SetTransform(old_xf);
    }
}

void MetroApp::DrawSettingsFlyout(const MetroPalette& pal, float W, float H) {
    float p = flyout_anim_.value;

    // Subtle dim scrim over app behind flyout
    brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.32f * p));
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, H), brush_);

    float fx = W - kFlyoutW * p;
    D2D1_RECT_F panel = D2D1::RectF(fx, kTopChromeH, fx + kFlyoutW, H);

    brush_->SetColor(pal.flyout_bg);
    rt_->FillRectangle(panel, brush_);
    brush_->SetColor(pal.flyout_border);
    rt_->FillRectangle(D2D1::RectF(fx, kTopChromeH, fx + 2.0f, H), brush_);

    // Iconic Windows 8 Settings Charm Header (Accent band + circular "←" back button + "Settings")
    brush_->SetColor(pal.accent);
    rt_->FillRectangle(D2D1::RectF(fx, kTopChromeH, fx + kFlyoutW, kTopChromeH + 74.0f), brush_);

    flyout_back_rect_ = D2D1::RectF(fx + 22.0f, kTopChromeH + 21.0f, fx + 54.0f, kTopChromeH + 53.0f);
    float bcx = (flyout_back_rect_.left + flyout_back_rect_.right) * 0.5f;
    float bcy = (flyout_back_rect_.top + flyout_back_rect_.bottom) * 0.5f;
    if (PtIn(flyout_back_rect_, mouse_x_, mouse_y_)) {
        brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bcx, bcy), 16.0f, 16.0f), brush_);
    }
    brush_->SetColor(HexColor(0xFFFFFF));
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(bcx, bcy), 15.0f, 15.0f), brush_, 1.8f);
    DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::BackArrow, bcx, bcy, 15.0f, 1.8f);

    rt_->DrawTextW(L"Settings", 8, tf_reading_h_, D2D1::RectF(fx + 66.0f, kTopChromeH + 18.0f, fx + kFlyoutW - 16.0f, kTopChromeH + 60.0f), brush_);

    float y = kTopChromeH + 92.0f;

    // 1. Metro Accent Color Tiles
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Accent Color", 12, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + kFlyoutW - 26.0f, y + 22.0f), brush_);
    y += 28.0f;

    for (int i = 0; i < kAccentPresetCount; ++i) {
        float tx = fx + 26.0f + static_cast<float>(i) * 48.0f;
        flyout_accent_rects_[i] = D2D1::RectF(tx, y, tx + 40.0f, y + 40.0f);
        brush_->SetColor(HexColor(kAccentPresets[i].primary));
        rt_->FillRectangle(flyout_accent_rects_[i], brush_);
        if (i == accent_idx_) {
            brush_->SetColor(HexColor(0xFFFFFF));
            rt_->DrawRectangle(D2D1::RectF(tx + 3.0f, y + 3.0f, tx + 37.0f, y + 37.0f), brush_, 2.0f);
            DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::Check, tx + 20.0f, y + 20.0f, 16.0f, 2.0f);
        }
    }
    y += 58.0f;

    // 2. Authentic Windows 8.1 Metro ToggleSwitch (50x19 outer frame, 2px stroke, 2px inner gap, 12x19 flush thumb)
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Dark Theme", 10, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + kFlyoutW - 26.0f, y + 22.0f), brush_);
    y += 28.0f;

    flyout_dark_rect_ = D2D1::RectF(fx + 26.0f, y, fx + 76.0f, y + 19.0f);
    float sw = dark_switch_anim_.value;
    // Outer 2px border
    brush_->SetColor(dark_mode_ ? HexColor(0x767676) : HexColor(0xA6A6A6));
    rt_->DrawRectangle(D2D1::RectF(flyout_dark_rect_.left + 1.0f, flyout_dark_rect_.top + 1.0f,
                                   flyout_dark_rect_.right - 1.0f, flyout_dark_rect_.bottom - 1.0f), brush_, 2.0f);
    // Inner fill bar inset 4px from outer edges (2px stroke + 2px crisp gap)
    D2D1_RECT_F inner_track = D2D1::RectF(flyout_dark_rect_.left + 4.0f, flyout_dark_rect_.top + 4.0f,
                                          flyout_dark_rect_.right - 4.0f, flyout_dark_rect_.bottom - 4.0f);
    brush_->SetColor(LerpColor(dark_mode_ ? HexColor(0x4A4A4A) : HexColor(0xB5B5B5), pal.accent, sw));
    rt_->FillRectangle(inner_track, brush_);
    // Crisp flush 12x19 Metro thumb
    float thumb_x = flyout_dark_rect_.left + sw * 38.0f;
    brush_->SetColor(dark_mode_ ? HexColor(0xFFFFFF) : HexColor(0x1B1B1B));
    rt_->FillRectangle(D2D1::RectF(thumb_x, flyout_dark_rect_.top, thumb_x + 12.0f, flyout_dark_rect_.bottom), brush_);

    brush_->SetColor(pal.text_secondary);
    rt_->DrawTextW(dark_mode_ ? L"On" : L"Off", dark_mode_ ? 2 : 3, tf_sender_,
        D2D1::RectF(fx + 90.0f, y - 1.0f, fx + 154.0f, y + 21.0f), brush_);
    y += 40.0f;

    // 3. Multi-Account Manager
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Accounts", 8, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + kFlyoutW - 26.0f, y + 22.0f), brush_);
    y += 28.0f;

    flyout_add_toggle_rect_ = D2D1::RectF(fx + 26.0f, y, fx + 158.0f, y + 32.0f);
    brush_->SetColor(PtIn(flyout_add_toggle_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
    rt_->FillRectangle(flyout_add_toggle_rect_, brush_);
    brush_->SetColor(HexColor(0xFFFFFF));
    const wchar_t* add_txt = flyout_add_mode_ ? L"Back to List" : L"+ Add Account";
    rt_->DrawTextW(add_txt, static_cast<UINT32>(wcslen(add_txt)), tf_btn_center_, flyout_add_toggle_rect_, brush_);
    y += 44.0f;

    flyout_remove_rects_.clear();
    if (!flyout_add_mode_) {
        for (const auto& acc : accounts_) {
            D2D1_RECT_F card = D2D1::RectF(fx + 26.0f, y, fx + kFlyoutW - 26.0f, y + 48.0f);
            brush_->SetColor(pal.list_bg);
            rt_->FillRectangle(card, brush_);
            std::wstring em = Utf8ToW(acc.email.c_str());
            std::wstring hs = Utf8ToW(acc.imap_host.c_str());
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(em.c_str(), static_cast<UINT32>(em.size()), tf_sender_,
                D2D1::RectF(card.left + 10.0f, card.top + 6.0f, card.right - 70.0f, card.top + 26.0f), brush_);
            brush_->SetColor(pal.text_muted);
            rt_->DrawTextW(hs.c_str(), static_cast<UINT32>(hs.size()), tf_caption_,
                D2D1::RectF(card.left + 10.0f, card.top + 26.0f, card.right - 70.0f, card.top + 44.0f), brush_);

            D2D1_RECT_F rem = D2D1::RectF(card.right - 66.0f, card.top + 10.0f, card.right - 8.0f, card.top + 38.0f);
            flyout_remove_rects_.push_back({ acc.account_id, rem });
            brush_->SetColor(PtIn(rem, mouse_x_, mouse_y_) ? HexColor(0xE81123) : pal.list_hover);
            rt_->FillRectangle(rem, brush_);
            brush_->SetColor(PtIn(rem, mouse_x_, mouse_y_) ? HexColor(0xFFFFFF) : pal.text_primary);
            rt_->DrawTextW(L"Remove", 6, tf_btn_center_, rem, brush_);
            y += 56.0f;
        }
    } else {
        float fy = kTopChromeH + 344.0f;
        const wchar_t* labels[4] = { L"Email", L"Password / App Password", L"IMAP Host (Port 993)", L"SMTP Host (Port 465)" };
        for (int i = 0; i < 4; ++i) {
            float ly = fy + static_cast<float>(i) * 52.0f;
            brush_->SetColor(pal.text_secondary);
            rt_->DrawTextW(labels[i], static_cast<UINT32>(wcslen(labels[i])), tf_caption_,
                D2D1::RectF(fx + 26.0f, ly, fx + kFlyoutW - 26.0f, ly + 18.0f), brush_);
            D2D1_RECT_F box = D2D1::RectF(fx + 26.0f, ly + 20.0f, fx + kFlyoutW - 26.0f, ly + 48.0f);
            brush_->SetColor(pal.input_bg);
            rt_->FillRectangle(box, brush_);
            brush_->SetColor(pal.input_border);
            rt_->DrawRectangle(box, brush_, 1.5f);
        }

        float py = fy + 216.0f;
        flyout_proxy_rect_ = D2D1::RectF(fx + 26.0f, py, fx + kFlyoutW - 26.0f, py + 26.0f);
        brush_->SetColor(pal.text_primary);
        rt_->DrawRectangle(D2D1::RectF(fx + 26.0f, py + 4.0f, fx + 44.0f, py + 22.0f), brush_, 1.5f);
        if (flyout_direct_proxy_) {
            brush_->SetColor(pal.accent);
            rt_->FillRectangle(D2D1::RectF(fx + 29.0f, py + 7.0f, fx + 41.0f, py + 19.0f), brush_);
        }
        brush_->SetColor(pal.text_primary);
        rt_->DrawTextW(L"Bypass system proxy (Direct)", 28, tf_caption_,
            D2D1::RectF(fx + 52.0f, py + 4.0f, fx + kFlyoutW - 26.0f, py + 24.0f), brush_);

        flyout_save_rect_ = D2D1::RectF(fx + 26.0f, py + 38.0f, fx + 178.0f, py + 72.0f);
        brush_->SetColor(PtIn(flyout_save_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
        rt_->FillRectangle(flyout_save_rect_, brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        rt_->DrawTextW(L"Save & Connect", 14, tf_btn_center_, flyout_save_rect_, brush_);
    }

    // 4. Interface Era Switcher pinned at bottom of Settings Charm
    float ey = H - 72.0f;
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(fx + 20.0f, ey - 8.0f, fx + kFlyoutW - 20.0f, ey - 7.0f), brush_);
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Interface Era (Restart & Remember)", 34, tf_caption_,
        D2D1::RectF(fx + 26.0f, ey - 1.0f, fx + kFlyoutW - 26.0f, ey + 17.0f), brush_);
    auto saved_era = BurnMail::Windows::LoadPreferredEra();
    float ew = (kFlyoutW - 52.0f - 16.0f) / 5.0f;
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        auto era = static_cast<BurnMail::Windows::UiEra>(i);
        float ex = fx + 26.0f + static_cast<float>(i) * (ew + 4.0f);
        flyout_era_rects_[i] = D2D1::RectF(ex, ey + 20.0f, ex + ew, ey + 50.0f);
        bool act = (saved_era == era);
        bool hv  = PtIn(flyout_era_rects_[i], mouse_x_, mouse_y_);
        brush_->SetColor(act ? pal.accent : (hv ? pal.list_hover : pal.list_bg));
        rt_->FillRectangle(flyout_era_rects_[i], brush_);
        brush_->SetColor(act ? HexColor(0xFFFFFF) : pal.text_primary);
        const wchar_t* lbl = BurnMail::Windows::UiEraShortName(era);
        rt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), tf_btn_center_, flyout_era_rects_[i], brush_);
    }
}

void MetroApp::DrawToast(const MetroPalette& pal, float W) {
    float p = toast_anim_.value;
    float tw = 330.0f;
    float th = 68.0f;
    float tx = W - (tw + 16.0f) * p;
    float ty = kTopChromeH + 14.0f;

    brush_->SetColor(pal.accent);
    rt_->FillRectangle(D2D1::RectF(tx, ty, tx + tw, ty + th), brush_);
    brush_->SetColor(HexColor(0xFFFFFF));
    rt_->DrawTextW(toast_title_.c_str(), static_cast<UINT32>(toast_title_.size()), tf_sender_b_,
        D2D1::RectF(tx + 14.0f, ty + 10.0f, tx + tw - 14.0f, ty + 32.0f), brush_);
    brush_->SetColor(HexColor(0xFFFFFF, 0.88f));
    rt_->DrawTextW(toast_body_.c_str(), static_cast<UINT32>(toast_body_.size()), tf_caption_,
        D2D1::RectF(tx + 14.0f, ty + 34.0f, tx + tw - 14.0f, ty + th - 8.0f), brush_);
}

void MetroApp::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;

    if (drag_nav_split_) {
        nav_width_ = std::clamp(drag_start_w_ + (x - drag_start_x_), 180.0f, std::min(420.0f, client_w_ - list_width_ - 320.0f));
        LayoutNativeControls();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (drag_list_split_) {
        list_width_ = std::clamp(drag_start_w_ + (x - drag_start_x_), 250.0f, std::min(560.0f, client_w_ - nav_width_ - 320.0f));
        LayoutNativeControls();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    int new_cap = -1;
    if (PtIn(cap_min_rect_, x, y)) new_cap = 0;
    else if (PtIn(cap_max_rect_, x, y)) new_cap = 1;
    else if (PtIn(cap_close_rect_, x, y)) new_cap = 2;

    int new_nav = -1;
    if (!flyout_open_ && x < nav_width_ && y >= kTopChromeH + 66.0f && y < client_h_ - 84.0f) {
        for (size_t i = 0; i < nav_items_.size(); ++i) {
            if (PtIn(nav_items_[i].rect, x, y)) {
                new_nav = static_cast<int>(i);
                break;
            }
        }
    }

    int new_msg = -1;
    if (!flyout_open_ && x >= nav_width_ && x <= nav_width_ + list_width_ && y >= kTopChromeH + 132.0f) {
        int idx = static_cast<int>((y - (kTopChromeH + 132.0f) + list_scroll_.pos) / kMsgRowH);
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) new_msg = idx;
    }

    int new_appbar = 0;
    if (appbar_open_) {
        for (const auto& b : appbar_buttons_) {
            if (PtIn(b.rect, x, y)) { new_appbar = b.id; break; }
        }
    }

    int new_cmd = 0;
    if (!flyout_open_ && !compose_open_) {
        for (const auto& b : reading_cmd_buttons_) {
            if (PtIn(b.rect, x, y)) { new_cmd = b.id; break; }
        }
    }

    bool changed = (hover_cap_btn_ != new_cap) || (hover_nav_idx_ != new_nav)
                || (hover_msg_idx_ != new_msg) || (hover_appbar_id_ != new_appbar)
                || (hover_cmd_id_ != new_cmd)
                || flyout_open_ || compose_open_ || inline_reply_open_
                || PtIn(nav_new_btn_rect_, x, y) || PtIn(nav_settings_rect_, x, y)
                || PtIn(nav_appbar_rect_, x, y) || PtIn(sync_btn_rect_, x, y)
                || PtIn(peek_bar_rect_, x, y);

    hover_cap_btn_ = new_cap;
    hover_nav_idx_ = new_nav;
    hover_msg_idx_ = new_msg;
    hover_appbar_id_ = new_appbar;
    hover_cmd_id_ = new_cmd;
    if (changed && !anim_timer_on_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MetroApp::OnLButtonDown(float x, float y) {
    SetFocus(hwnd_);

    // Draggable splitters
    if (!flyout_open_ && y >= kTopChromeH) {
        if (std::fabs(x - nav_width_) <= 5.0f) {
            drag_nav_split_ = true;
            drag_start_x_ = x;
            drag_start_w_ = nav_width_;
            SetCapture(hwnd_);
            return;
        }
        if (std::fabs(x - (nav_width_ + list_width_)) <= 5.0f) {
            drag_list_split_ = true;
            drag_start_x_ = x;
            drag_start_w_ = list_width_;
            SetCapture(hwnd_);
            return;
        }
    }

    // Trigger tactile Windows 8 Metro press-down scale snap!
    if (hover_appbar_id_ != 0) {
        pressed_kind_ = 3;
        pressed_idx_ = hover_appbar_id_;
        press_scale_anim_.AnimateTo(0.92f, 0.08f);
        EnsureAnimTimer();
    } else if (hover_nav_idx_ >= 0) {
        pressed_kind_ = 1;
        pressed_idx_ = hover_nav_idx_;
        press_scale_anim_.AnimateTo(0.965f, 0.08f);
        EnsureAnimTimer();
    } else if (hover_msg_idx_ >= 0) {
        pressed_kind_ = 2;
        pressed_idx_ = hover_msg_idx_;
        press_scale_anim_.AnimateTo(0.975f, 0.08f);
        EnsureAnimTimer();
    }
}

void MetroApp::OnLButtonUp(float x, float y) {
    if (drag_nav_split_ || drag_list_split_) {
        drag_nav_split_ = false;
        drag_list_split_ = false;
        ReleaseCapture();
        SaveSettingsToRegistry();
        float rw = std::max(260.0f, client_w_ - nav_width_ - list_width_ - 64.0f);
        if (html_canvas_.HasDocument()) html_canvas_.Layout(rw);
        if (compose_open_ && compose_preview_ && preview_canvas_.HasDocument()) preview_canvas_.Layout(rw);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    pressed_kind_ = 0;
    pressed_idx_ = -1;
    press_scale_anim_.AnimateTo(1.0f, 0.14f);
    EnsureAnimTimer();

    // Caption buttons
    if (PtIn(cap_min_rect_, x, y)) { ShowWindow(hwnd_, SW_MINIMIZE); return; }
    if (PtIn(cap_max_rect_, x, y)) { ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE); return; }
    if (PtIn(cap_close_rect_, x, y)) { PostMessageW(hwnd_, WM_CLOSE, 0, 0); return; }

    // Settings Charm Flyout interactions
    if (flyout_open_) {
        if (x < client_w_ - kFlyoutW) {
            SetFlyoutOpen(false);
            return;
        }
        if (PtIn(flyout_back_rect_, x, y)) {
            if (flyout_add_mode_) {
                flyout_add_mode_ = false;
                LayoutNativeControls();
            } else {
                SetFlyoutOpen(false);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        for (int i = 0; i < kAccentPresetCount; ++i) {
            if (PtIn(flyout_accent_rects_[i], x, y)) {
                accent_idx_ = i;
                UpdateEditBrush();
                SaveSettingsToRegistry();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
        if (PtIn(flyout_dark_rect_, x, y)) {
            dark_mode_ = !dark_mode_;
            dark_switch_anim_.AnimateTo(dark_mode_ ? 1.0f : 0.0f, 0.22f);
            UpdateEditBrush();
            SaveSettingsToRegistry();
            EnsureAnimTimer();
            return;
        }
        for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
            if (PtIn(flyout_era_rects_[i], x, y)) {
                auto era = static_cast<BurnMail::Windows::UiEra>(i);
                auto concrete = (era == BurnMail::Windows::UiEra::Auto) ? BurnMail::Windows::DetectOsDefaultEra() : era;
                if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Metro, hwnd_)) {
                    ShowToast(L"UI Not Built", L"Build the target UI with xmake first.");
                } else if (concrete == BurnMail::Windows::UiEra::Metro) {
                    ShowToast(L"Preference Saved", BurnMail::Windows::UiEraDisplayName(era));
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
        }
        if (PtIn(flyout_add_toggle_rect_, x, y)) {
            flyout_add_mode_ = !flyout_add_mode_;
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (flyout_add_mode_) {
            if (PtIn(flyout_proxy_rect_, x, y)) {
                flyout_direct_proxy_ = !flyout_direct_proxy_;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
            if (PtIn(flyout_save_rect_, x, y)) {
                SavedAccount acc;
                acc.email = GetEditUtf8(edit_acc_email_);
                acc.account_id = acc.email;
                acc.password = GetEditUtf8(edit_acc_pass_);
                acc.imap_host = GetEditUtf8(edit_acc_imap_);
                acc.smtp_host = GetEditUtf8(edit_acc_smtp_);
                acc.direct_proxy = flyout_direct_proxy_;
                if (acc.email.empty() || acc.imap_host.empty() || acc.password.empty()) {
                    ShowToast(L"Missing Fields", L"Please fill Email, Password, and IMAP Host.");
                    return;
                }
                if (acc.smtp_host.empty()) acc.smtp_host = acc.imap_host;
                EnsureClientOpen(acc.direct_proxy);
                for (const auto& ex : accounts_) RegisterAccountInCore(ex);
                if (RegisterAccountInCore(acc)) {
                    SaveAccountToVault(acc);
                    bool found = false;
                    for (auto& ex : accounts_) {
                        if (ex.account_id == acc.account_id) { ex = acc; found = true; break; }
                    }
                    if (!found) accounts_.push_back(acc);
                    flyout_add_mode_ = false;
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
            for (const auto& pair : flyout_remove_rects_) {
                if (PtIn(pair.second, x, y)) {
                    std::string rem_id = pair.first;
                    if (client_) bm_account_remove(client_, rem_id.c_str(), nullptr);
                    RemoveAccountFromVault(rem_id);
                    accounts_.erase(std::remove_if(accounts_.begin(), accounts_.end(),
                        [&](const SavedAccount& a) { return a.account_id == rem_id; }), accounts_.end());
                    folders_by_account_.erase(rem_id);
                    RebuildNavItems();
                    RefreshMessageList();
                    ShowToast(L"Account Removed", Utf8ToW(rem_id.c_str()));
                    return;
                }
            }
        }
        return;
    }

    // Bottom AppBar interactions
    if (appbar_open_) {
        if (y < client_h_ - kAppBarH) {
            SetAppBarOpen(false);
        } else {
            for (const auto& b : appbar_buttons_) {
                if (b.enabled && PtIn(b.rect, x, y)) {
                    SetAppBarOpen(false);
                    switch (b.id) {
                        case kAppBarSync: SyncCurrentViewAsync(); break;
                        case kAppBarNew: OpenCompose(true); break;
                        case kAppBarReply: OpenInlineReply(true); break;
                        case kAppBarRead: if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); break;
                        case kAppBarStar: if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); break;
                        case kAppBarTheme:
                            dark_mode_ = !dark_mode_;
                            dark_switch_anim_.AnimateTo(dark_mode_ ? 1.0f : 0.0f, 0.22f);
                            UpdateEditBrush();
                            SaveSettingsToRegistry();
                            EnsureAnimTimer();
                            break;
                        case kAppBarSettings: SetFlyoutOpen(true); break;
                    }
                    return;
                }
            }
            return;
        }
    }

    // Peek strip at bottom
    if (PtIn(peek_bar_rect_, x, y)) {
        SetAppBarOpen(true);
        return;
    }

    // Nav rail buttons
    if (PtIn(nav_new_btn_rect_, x, y)) { OpenCompose(true); return; }
    if (PtIn(nav_settings_rect_, x, y)) { SetFlyoutOpen(true); return; }
    if (PtIn(nav_appbar_rect_, x, y)) { ToggleAppBar(); return; }

    // Nav folder tree selection
    if (x < nav_width_ && y >= kTopChromeH + 66.0f && y < client_h_ - 84.0f) {
        for (const auto& item : nav_items_) {
            if (PtIn(item.rect, x, y)) {
                if (!item.is_account) {
                    active_nav_ = item;
                    list_scroll_.JumpTo(0.0f);
                    RefreshMessageList();
                    list_enter_anim_.Restart(0.0f, 1.0f, 0.42f);
                    EnsureAnimTimer();
                }
                return;
            }
        }
    }

    // Message list header: Sync & Filter Pivot
    if (PtIn(sync_btn_rect_, x, y)) { SyncCurrentViewAsync(); return; }
    for (int i = 0; i < 3; ++i) {
        if (PtIn(filter_rects_[i], x, y)) {
            filter_ = static_cast<FilterKind>(i);
            list_scroll_.JumpTo(0.0f);
            RefreshMessageList();
            list_enter_anim_.Restart(0.0f, 1.0f, 0.36f);
            EnsureAnimTimer();
            return;
        }
    }

    // Message row click
    if (x >= nav_width_ && x <= nav_width_ + list_width_ && y >= kTopChromeH + 132.0f) {
        int idx = static_cast<int>((y - (kTopChromeH + 132.0f) + list_scroll_.pos) / kMsgRowH);
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
            if (compose_open_) OpenCompose(false);
            OpenInlineReply(false);
            LoadAndShowMessage(messages_[static_cast<size_t>(idx)]);
            return;
        }
    }

    // Compose mode buttons
    if (compose_open_) {
        if (PtIn(compose_discard_rect_, x, y)) { OpenCompose(false); return; }
        if (PtIn(compose_md_rect_, x, y)) {
            compose_markdown_ = !compose_markdown_;
            if (compose_preview_) UpdateComposePreview();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (PtIn(compose_write_rect_, x, y)) {
            compose_preview_ = false;
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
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

    // Reading mode command bar
    for (const auto& btn : reading_cmd_buttons_) {
        if (btn.enabled && PtIn(btn.rect, x, y)) {
            switch (btn.id) {
                case kCmdReply: OpenInlineReply(!inline_reply_open_); break;
                case kCmdRead:  if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); break;
                case kCmdStar:  if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); break;
                case kCmdAppBar: ToggleAppBar(); break;
            }
            return;
        }
    }

    // Inline reply buttons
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

    // Link click inside Direct2D HTML body
    if (has_active_msg_ && PtIn(html_area_rect_, x, y)) {
        float lx = x - (html_area_rect_.left + 16.0f);
        float ly = y - (html_area_rect_.top + 14.0f) + reading_scroll_.pos;
        std::string url = html_canvas_.HitTestLink(lx, ly);
        if (!url.empty()) {
            std::wstring wurl = Utf8ToW(url.c_str());
            ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowToast(L"Opened Link", wurl);
        }
    }
}

void MetroApp::OnLButtonDblClk(float x, float y) {
    if (y >= kTopChromeH) {
        if (std::fabs(x - nav_width_) <= 6.0f) {
            nav_width_ = 248.0f;
            LayoutNativeControls();
            SaveSettingsToRegistry();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (std::fabs(x - (nav_width_ + list_width_)) <= 6.0f) {
            list_width_ = 356.0f;
            LayoutNativeControls();
            SaveSettingsToRegistry();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }
}

void MetroApp::OnRButtonUp(float, float) {
    if (flyout_open_) {
        SetFlyoutOpen(false);
    } else {
        ToggleAppBar();
    }
}

void MetroApp::OnMouseWheel(float x, float, int delta) {
    float step = -static_cast<float>(delta) * 0.75f;
    if (x < nav_width_) {
        nav_scroll_.AddDelta(step);
    } else if (x < nav_width_ + list_width_) {
        list_scroll_.AddDelta(step);
    } else {
        reading_scroll_.AddDelta(step);
    }
    EnsureAnimTimer();
}

void MetroApp::OnKeyDown(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt  = (GetKeyState(VK_MENU) & 0x8000) != 0;

    if (vk == VK_ESCAPE) {
        if (flyout_open_) SetFlyoutOpen(false);
        else if (appbar_open_) SetAppBarOpen(false);
        else if (inline_reply_open_) OpenInlineReply(false);
        else if (compose_open_) OpenCompose(false);
        return;
    }
    if (alt && vk == 'A') { ToggleAppBar(); return; }
    if (vk == VK_F5) { SyncCurrentViewAsync(); return; }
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

void MetroApp::ToggleAppBar() {
    SetAppBarOpen(!appbar_open_);
}

void MetroApp::SetAppBarOpen(bool open) {
    appbar_open_ = open;
    appbar_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.28f);
    EnsureAnimTimer();
}

void MetroApp::SetFlyoutOpen(bool open) {
    flyout_open_ = open;
    if (open) SetAppBarOpen(false);
    flyout_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.32f);
    LayoutNativeControls();
    EnsureAnimTimer();
}

void MetroApp::ShowToast(const std::wstring& title, const std::wstring& body) {
    toast_title_ = title;
    toast_body_ = body;
    toast_hold_sec_ = 3.2f;
    toast_anim_.AnimateTo(1.0f, 0.30f);
    EnsureAnimTimer();
}

bool MetroApp::EnsureClientOpen(bool direct_proxy) {
    if (client_ && current_direct_proxy_ == direct_proxy) return true;
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    opts.db_path = "burnmail_metro.db";
    opts.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Failed to initialize core"));
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    return true;
}

bool MetroApp::RegisterAccountInCore(const SavedAccount& acc) {
    if (!client_) return false;
    bm_account_config_t cfg{};
    cfg.struct_size = sizeof(cfg);
    cfg.account_id = acc.account_id.c_str();
    cfg.email = acc.email.c_str();
    cfg.display_name = acc.display_name.empty() ? nullptr : acc.display_name.c_str();
    cfg.provider = BM_PROVIDER_IMAP_SMTP;
    cfg.auth_kind = BM_AUTH_PASSWORD;
    cfg.imap = { acc.imap_host.c_str(), acc.imap_port, acc.imap_port == 143 ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS };
    cfg.smtp = { acc.smtp_host.c_str(), acc.smtp_port, acc.smtp_port == 587 ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS };
    cfg.username = acc.email.c_str();
    cfg.password = acc.password.c_str();

    bm_error_t* err = nullptr;
    if (bm_account_upsert(client_, &cfg, &err) != BM_OK) {
        ShowToast(L"Account Error", Utf8ToW(err ? err->message : "Upsert failed"));
        bm_error_free(err);
        return false;
    }
    return true;
}

std::string MetroApp::EmailForAccountId(const std::string& id) const {
    for (const auto& a : accounts_) {
        if (a.account_id == id) return a.email;
    }
    return id;
}

void MetroApp::RebuildNavItems() {
    nav_items_.clear();
    if (accounts_.empty()) return;

    nav_items_.push_back({ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", 0, {} });

    for (const auto& acc : accounts_) {
        nav_items_.push_back({ false, true, acc.account_id, "", acc.email, Utf8ToW(acc.email.c_str()), 0, {} });
        auto it = folders_by_account_.find(acc.account_id);
        if (it != folders_by_account_.end() && !it->second.empty()) {
            for (const auto& f : it->second) {
                nav_items_.push_back({ false, false, acc.account_id, f.folder_id, f.display_name, Utf8ToW(f.display_name.c_str()), 1, {} });
            }
        } else {
            nav_items_.push_back({ false, false, acc.account_id, "INBOX", "INBOX", L"INBOX", 1, {} });
        }
    }
}

void MetroApp::RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote) {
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

void MetroApp::RefreshMessageList() {
    messages_.clear();
    if (!client_ || accounts_.empty()) return;

    std::string q = GetEditUtf8(edit_search_);
    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = BM_OK;
    if (active_nav_.is_unified) {
        st = bm_query_unified_messages(client_, BM_FOLDER_INBOX, q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err);
    } else {
        st = bm_query_messages(client_, active_nav_.account_id.c_str(), active_nav_.folder_id.c_str(),
                               q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err);
    }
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

        if (has_active_msg_ && active_msg_.account_id == e.account_id
            && active_msg_.folder_id == e.folder_id && active_msg_.uid == e.uid) {
            active_msg_.flags = e.flags;
        }
        messages_.push_back(std::move(e));
    }
    bm_message_summary_list_free(list);
}

void MetroApp::SyncCurrentViewAsync() {
    if (!client_ || accounts_.empty() || syncing_) return;
    syncing_ = true;
    sync_dot_time_ = 0.0f;
    status_text_ = active_nav_.is_unified ? L"Syncing all inboxes..." : L"Syncing...";
    EnsureAnimTimer();

    bool unified = active_nav_.is_unified;
    std::string target_folder = active_nav_.folder_id;
    std::vector<std::string> aids;
    if (unified) {
        for (const auto& a : accounts_) aids.push_back(a.account_id);
    } else {
        aids.push_back(active_nav_.account_id);
    }

    std::thread([this, unified, target_folder, aids = std::move(aids)]() {
        std::wstring first_err;
        for (const auto& aid : aids) {
            bm_error_t* err = nullptr;
            bm_status_t st = bm_sync_folder(client_, aid.c_str(), unified ? "INBOX" : target_folder.c_str(),
                                            25, nullptr, nullptr, nullptr, &err);
            if (st != BM_OK && first_err.empty()) {
                first_err = Utf8ToW(err ? err->message : "Sync failed");
            }
            bm_error_free(err);
        }
        PostUiTask([this, first_err]() {
            syncing_ = false;
            RefreshMessageList();
            list_enter_anim_.Restart(0.0f, 1.0f, 0.42f);
            if (!first_err.empty()) {
                status_text_ = L"Sync issue";
                ShowToast(L"Sync Warning", first_err);
            } else {
                status_text_ = L"Up to date";
            }
            EnsureAnimTimer();
        });
    }).detach();
}

void MetroApp::LoadAndShowMessage(const MsgEntry& msg) {
    if (!client_) return;
    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    if (bm_fetch_message(client_, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(), nullptr, &detail, &err) != BM_OK || !detail) {
        ShowToast(L"Load Failed", Utf8ToW(err ? err->message : "Could not read message"));
        bm_error_free(err);
        return;
    }

    active_msg_ = msg;
    active_msg_.flags = detail->summary.flags;
    if (detail->summary.message_id) active_msg_.message_id = detail->summary.message_id;
    has_active_msg_ = true;

    if (detail->body_html && detail->body_html[0]) {
        active_is_plain_ = false;
        active_html_ = detail->body_html;
        active_plain_.clear();
    } else {
        active_is_plain_ = true;
        active_plain_ = (detail->body_plain && detail->body_plain[0]) ? detail->body_plain : "(empty message)";
        active_html_.clear();
    }
    bm_message_detail_free(detail);

    reading_scroll_.JumpTo(0.0f);
    float rw = std::max(260.0f, client_w_ - nav_width_ - list_width_ - 96.0f);
    RenderActiveBody(rw);

    reading_enter_anim_.Restart(0.0f, 1.0f, 0.36f);
    EnsureAnimTimer();
}

void MetroApp::RenderActiveBody(float viewport_w) {
    std::string html = active_html_;
    if (active_is_plain_) {
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:0'>"
             + EscapeHtml(active_plain_) + "</body></html>";
    }
    html_canvas_.LoadHtml(html, viewport_w);
}

void MetroApp::ToggleMessageFlag(const MsgEntry& msg, uint32_t flag) {
    if (!client_) return;
    bool has_it = (msg.flags & flag) != 0;
    uint32_t add_f = has_it ? 0 : flag;
    uint32_t rem_f = has_it ? flag : 0;
    status_text_ = L"Updating...";
    InvalidateRect(hwnd_, nullptr, FALSE);

    std::thread([this, msg, add_f, rem_f]() {
        const char* uid_ptr = msg.uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, msg.account_id.c_str(), msg.folder_id.c_str(),
                                              &uid_ptr, 1, add_f, rem_f, nullptr, &err);
        std::wstring em = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        PostUiTask([this, st, em]() {
            if (st == BM_OK) {
                status_text_ = L"Updated";
                RefreshMessageList();
            } else {
                status_text_ = L"Update failed";
                ShowToast(L"Flag Error", em);
            }
        });
    }).detach();
}

void MetroApp::OpenCompose(bool open) {
    if (open && accounts_.empty()) {
        ShowToast(L"No Account", L"Add an account in Settings first.");
        SetFlyoutOpen(true);
        return;
    }
    compose_open_ = open;
    compose_preview_ = false;
    if (open) {
        OpenInlineReply(false);
        SetEditUtf8(edit_compose_to_, "");
        SetEditUtf8(edit_compose_subj_, "");
        SetEditUtf8(edit_compose_body_, "");
        reading_enter_anim_.Restart(0.0f, 1.0f, 0.34f);
        EnsureAnimTimer();
    }
    LayoutNativeControls();
    if (open && edit_compose_to_) SetFocus(edit_compose_to_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MetroApp::OpenInlineReply(bool open) {
    inline_reply_open_ = open;
    if (open) SetEditUtf8(edit_inline_reply_, "");
    inline_reply_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.28f);
    LayoutNativeControls();
    EnsureAnimTimer();
}

void MetroApp::UpdateComposePreview() {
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
            BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 15.0f };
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
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:0'>"
             + EscapeHtml(body) + "</body></html>";
    }
    float rw = std::max(260.0f, client_w_ - nav_width_ - list_width_ - 96.0f);
    preview_canvas_.SetInlineAssets(std::move(assets));
    preview_canvas_.LoadHtml(html, rw);
}

void MetroApp::ScheduleComposeLspSync() {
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

void MetroApp::TriggerComposeCompletion() {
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

void MetroApp::SendMailAsync(
    const std::string& from_account_id,
    const std::string& to,
    const std::string& subject,
    const std::string& body,
    const std::string& in_reply_to,
    bool is_inline,
    bool compile_markdown
) {
    if (!client_ || from_account_id.empty()) return;
    if (to.empty()) {
        ShowToast(L"Missing Recipient", L"Enter a recipient email address.");
        return;
    }
    sending_ = true;
    status_text_ = L"Sending...";
    InvalidateRect(hwnd_, nullptr, FALSE);

    std::thread([this, from_account_id, to, subject, body, in_reply_to, is_inline, compile_markdown]() {
        bm_compiled_markdown_t* compiled = nullptr;
        std::vector<bm_attachment_input_t> inline_atts;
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
                BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 15.0f };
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
                    bm_attachment_input_t att{};
                    att.filename = a.filename;
                    att.mime_type = a.mime_type;
                    att.data = a.data;
                    att.data_len = a.data_len;
                    att.content_id = a.content_id;
                    att.is_inline = true;
                    inline_atts.push_back(att);
                }
            }
            bm_error_free(merr);
        }

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        draft.subject = subject.c_str();
        draft.body_plain = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) draft.body_html = compiled->html;
        if (!inline_atts.empty()) {
            draft.attachments = inline_atts.data();
            draft.attachment_count = inline_atts.size();
        }
        if (!in_reply_to.empty()) {
            draft.in_reply_to = in_reply_to.c_str();
            draft.references = in_reply_to.c_str();
        }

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
                else OpenCompose(false);
                ShowToast(L"Message Sent", L"Delivered via SMTP.");
            } else {
                status_text_ = L"Send failed";
                ShowToast(L"Send Failed", em);
            }
        });
    }).detach();
}

void MetroApp::SaveSettingsToRegistry() const {
    DWORD acc = static_cast<DWORD>(accent_idx_);
    DWORD drk = dark_mode_ ? 1 : 0;
    DWORD nw  = static_cast<DWORD>(nav_width_ + 0.5f);
    DWORD lw  = static_cast<DWORD>(list_width_ + 0.5f);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"AccentIndex", REG_DWORD, &acc, sizeof(acc));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"DarkMode", REG_DWORD, &drk, sizeof(drk));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"NavWidth", REG_DWORD, &nw, sizeof(nw));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"ListWidth", REG_DWORD, &lw, sizeof(lw));
}

void MetroApp::LoadSettingsFromRegistry() {
    DWORD val = 0, cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"AccentIndex", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val < static_cast<DWORD>(kAccentPresetCount)) {
        accent_idx_ = static_cast<int>(val);
    }
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"DarkMode", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS) {
        dark_mode_ = (val != 0);
    }
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"NavWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 180 && val <= 420) {
        nav_width_ = static_cast<float>(val);
    }
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Metro", L"ListWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 250 && val <= 560) {
        list_width_ = static_cast<float>(val);
    }
}

} // namespace BurnMail::Metro
