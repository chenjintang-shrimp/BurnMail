#include "MetroApp.h"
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

namespace BurnMail::Metro {
namespace {

constexpr UINT WM_APP_UITASK = WM_APP + 1;
constexpr UINT_PTR kAnimTimerId = 1001;
constexpr UINT_PTR kAutoRefreshTimerId = 1002;

constexpr float kTopChromeH       = 32.0f;
constexpr float kAppBarH          = 88.0f;
constexpr float kPhoneAppBarH     = 56.0f;
constexpr float kPhoneAppBarOpenH = 204.0f;
constexpr float kFlyoutW          = 346.0f;
constexpr float kMsgRowH          = 88.0f;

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
constexpr int kAppBarPhone    = 208;

// Windows Phone AppBar & Drawer action IDs
constexpr int kWpActNew        = 401;
constexpr int kWpActSync       = 402;
constexpr int kWpActSearch     = 403;
constexpr int kWpActFolders    = 404;
constexpr int kWpActBack       = 405;
constexpr int kWpActReply      = 406;
constexpr int kWpActRead       = 407;
constexpr int kWpActStar       = 408;
constexpr int kWpActSend       = 409;
constexpr int kWpActDiscard    = 410;
constexpr int kWpActFormat     = 411;
constexpr int kWpActPreview    = 412;
constexpr int kWpMenuTheme     = 420;
constexpr int kWpMenuSettings  = 421;
constexpr int kWpMenuDesktop   = 422;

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
    phone_page_anim_.Snap(1.0f);
    phone_pivot_anim_.Snap(1.0f);
    phone_drawer_anim_.Snap(0.0f);
    phone_appbar_anim_.Snap(0.0f);
}

MetroApp::~MetroApp() {
    alive_->store(false, std::memory_order_release);
    tray_.Shutdown();
    idle_watch_.StopAll();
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
    SafeRelease(tf_wp_app_hdr_);
    SafeRelease(tf_wp_pivot_);
    SafeRelease(tf_wp_menu_);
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
    make_tf(L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, 11.0f, &tf_wp_app_hdr_);
    make_tf(L"Segoe UI Light", DWRITE_FONT_WEIGHT_LIGHT, 38.0f, &tf_wp_pivot_);
    make_tf(L"Segoe UI Semilight", DWRITE_FONT_WEIGHT_SEMI_LIGHT, 17.5f, &tf_wp_menu_);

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

    bool show_flyout_inputs = flyout_open_ && flyout_add_mode_ && flyout_anim_.value > 0.96f;
    float fw = std::min(client_w_, kFlyoutW);
    float fx = client_w_ - fw * flyout_anim_.value;
    float fy = kTopChromeH + 344.0f;

    if (IsPhoneMode()) {
        bool blocked = flyout_open_ || phone_drawer_open_ || phone_appbar_expanded_;
        // Phone Search box (shown only when Search toggled in List view)
        bool show_search = (phone_view_ == PhoneView::List) && phone_search_open_ && !blocked;
        place(edit_search_, 22.0f, kTopChromeH + 92.0f, client_w_ - 44.0f, 24.0f, show_search);

        // Phone Compose inputs
        bool show_comp = (phone_view_ == PhoneView::Compose) && !blocked;
        float p_comp_att_off = compose_attachments_.empty() ? 0.0f : 36.0f;
        place(edit_compose_to_,   64.0f, kTopChromeH + 80.0f,  client_w_ - 82.0f, 24.0f, show_comp);
        place(edit_compose_subj_, 18.0f, kTopChromeH + 116.0f, client_w_ - 36.0f, 28.0f, show_comp);
        float pbody_top = kTopChromeH + 158.0f + p_comp_att_off;
        float pbody_h = std::max(80.0f, client_h_ - pbody_top - kPhoneAppBarH - 12.0f);
        place(edit_compose_body_, 18.0f, pbody_top, client_w_ - 36.0f, pbody_h, show_comp && !compose_preview_);

        // Phone Inline Reply box inside Reading view
        bool show_inline = (phone_view_ == PhoneView::Reading) && inline_reply_open_ && !blocked && inline_reply_anim_.value > 0.85f;
        float p_read_att_off = active_attachments_.empty() ? 0.0f : 36.0f;
        place(edit_inline_reply_, 22.0f, kTopChromeH + 162.0f + p_read_att_off, client_w_ - 44.0f, 84.0f, show_inline);
    } else {
        // Search box in Message List pane
        float list_x = nav_width_;
        place(edit_search_, list_x + 22.0f, kTopChromeH + 92.0f, list_width_ - 44.0f, 24.0f, true);

        // Full-pane Compose controls (dedicated From row above To/Subject so toolbar never overlaps!)
        float rx = nav_width_ + list_width_ + 1.0f;
        float rw = std::max(200.0f, client_w_ - rx);
        bool show_compose_inputs = compose_open_ && !flyout_open_;
        float comp_att_off = compose_attachments_.empty() ? 0.0f : 40.0f;
        place(edit_compose_to_,   rx + 84.0f, kTopChromeH + 106.0f, rw - 116.0f, 24.0f, show_compose_inputs);
        place(edit_compose_subj_, rx + 28.0f, kTopChromeH + 144.0f, rw - 56.0f, 30.0f, show_compose_inputs);
        float body_top = kTopChromeH + 194.0f + comp_att_off;
        float body_h = std::max(80.0f, client_h_ - (body_top + 6.0f) - (appbar_open_ ? kAppBarH + 12.0f : 28.0f));
        place(edit_compose_body_, rx + 30.0f, body_top, rw - 60.0f, body_h, show_compose_inputs && !compose_preview_);

        // Inline reply box inside Reading Mode
        bool show_inline = !compose_open_ && inline_reply_open_ && !flyout_open_ && inline_reply_anim_.value > 0.85f;
        float read_att_off = active_attachments_.empty() ? 0.0f : 38.0f;
        place(edit_inline_reply_, rx + 36.0f, kTopChromeH + 206.0f + read_att_off, rw - 72.0f, 92.0f, show_inline);
    }

    // Settings Charm Flyout Add-Account fields (shown once flyout settles)
    place(edit_acc_email_, fx + 28.0f, fy + 22.0f,  fw - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_pass_,  fx + 28.0f, fy + 74.0f,  fw - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_imap_,  fx + 28.0f, fy + 126.0f, fw - 56.0f, 24.0f, show_flyout_inputs);
    place(edit_acc_smtp_,  fx + 28.0f, fy + 178.0f, fw - 56.0f, 24.0f, show_flyout_inputs);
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
    wc.hIcon = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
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
    ConfigureAutoRefreshTimer(BurnMail::UiCommon::LoadAutoRefreshMinutes(), false);
    tray_.Initialize(hwnd_, hinst_, 101, L"LinCube.BurnMail.Metro", L"BurnMail", {
        [this]() { tray_.RestoreFromTray(); },
        [this]() { if (!syncing_ && client_ && !accounts_.empty()) SyncCurrentViewAsync(); },
        [this]() { really_quit_ = true; DestroyWindow(hwnd_); }
    });

    html_canvas_.SetOnImageReady([this, alive = alive_]() {
        if (!alive->load(std::memory_order_acquire)) return;
        PostUiTask([this, alive]() {
            if (!alive->load(std::memory_order_acquire) || !has_active_msg_ || compose_open_) return;
            float rw = IsPhoneMode()
                ? std::max(240.0f, client_w_ - 56.0f)
                : std::max(260.0f, client_w_ - nav_width_ - list_width_ - 72.0f);
            html_canvas_.Layout(rw, true);
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    });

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
        || phone_page_anim_.IsRunning()
        || phone_pivot_anim_.IsRunning()
        || phone_drawer_anim_.IsRunning()
        || phone_appbar_anim_.IsRunning()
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
    bool was_drawer_running = phone_drawer_anim_.IsRunning();
    bool was_pbar_running   = phone_appbar_anim_.IsRunning();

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
    keep_running |= phone_page_anim_.Update(dt);
    keep_running |= phone_pivot_anim_.Update(dt);
    keep_running |= phone_drawer_anim_.Update(dt);
    keep_running |= phone_appbar_anim_.Update(dt);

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
        || (was_appbar_running && !appbar_anim_.IsRunning())
        || (was_drawer_running && !phone_drawer_anim_.IsRunning())
        || (was_pbar_running   && !phone_appbar_anim_.IsRunning())) {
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

        case WM_GETMINMAXINFO:
        {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::round(340.0f * dpi_scale_));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::round(520.0f * dpi_scale_));
            return 0;
        }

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
            float left_block = (IsPhoneMode() && phone_view_ != PhoneView::List && !phone_drawer_open_ && !flyout_open_) ? 42.0f : 0.0f;
            if (ly < kTopChromeH && lx >= left_block && lx < client_w_ - 138.0f) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                if (!IsPhoneMode() && (drag_nav_split_ || drag_list_split_
                    || (std::fabs(mouse_x_ - nav_width_) <= 5.0f && mouse_y_ >= kTopChromeH)
                    || (std::fabs(mouse_x_ - (nav_width_ + list_width_)) <= 5.0f && mouse_y_ >= kTopChromeH))) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
                if (!flyout_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()
                    && (!IsPhoneMode() || phone_view_ == PhoneView::Reading)
                    && PtIn(html_area_rect_, mouse_x_, mouse_y_)) {
                    float pad_x = IsPhoneMode() ? 12.0f : 16.0f;
                    float pad_y = IsPhoneMode() ? 10.0f : 14.0f;
                    float lx = mouse_x_ - (html_area_rect_.left + pad_x);
                    float ly = mouse_y_ - (html_area_rect_.top + pad_y) + reading_scroll_.pos;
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
            UINT w = LOWORD(lp);
            UINT h = HIWORD(lp);
            client_w_ = static_cast<float>(w) / dpi_scale_;
            client_h_ = static_cast<float>(h) / dpi_scale_;
            if (rt_ && w > 0 && h > 0) {
                rt_->Resize(D2D1::SizeU(w, h));
            }
            bool now_phone = IsPhoneMode();
            if (now_phone != was_phone_mode_) {
                was_phone_mode_ = now_phone;
                if (now_phone) {
                    appbar_open_ = false;
                    appbar_anim_.Snap(0.0f);
                    phone_drawer_open_ = false;
                    phone_drawer_anim_.Snap(0.0f);
                    phone_appbar_expanded_ = false;
                    phone_appbar_anim_.Snap(0.0f);
                    phone_view_ = compose_open_ ? PhoneView::Compose : (has_active_msg_ ? PhoneView::Reading : PhoneView::List);
                    phone_page_dir_ = 1.0f;
                    phone_page_anim_.Restart(0.0f, 1.0f, 0.34f);
                    list_enter_anim_.Restart(0.0f, 1.0f, 0.38f);
                    EnsureAnimTimer();
                } else {
                    phone_drawer_open_ = false;
                    phone_drawer_anim_.Snap(0.0f);
                    phone_appbar_expanded_ = false;
                    phone_appbar_anim_.Snap(0.0f);
                    phone_search_open_ = false;
                    list_enter_anim_.Restart(0.0f, 1.0f, 0.32f);
                    EnsureAnimTimer();
                }
            }
            LayoutNativeControls();
            if (!drag_nav_split_ && !drag_list_split_) {
                float rw = now_phone
                    ? std::max(240.0f, client_w_ - 56.0f)
                    : std::max(260.0f, client_w_ - nav_width_ - list_width_ - 64.0f);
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

void MetroApp::Render() {
    if (!CreateDeviceResources()) return;

    rt_->BeginDraw();
    auto pal = BuildPalette(accent_idx_, dark_mode_);
    rt_->Clear(pal.reading_bg);

    float W = client_w_;
    float H = client_h_;

    if (IsPhoneMode()) {
        // Responsive Windows Phone 8.1 / Windows 10 Mobile Lumia Mode!
        if (phone_view_ == PhoneView::Compose) {
            DrawPhoneComposeScreen(pal, W, H);
        } else if (phone_view_ == PhoneView::Reading && has_active_msg_) {
            DrawPhoneReadingScreen(pal, W, H);
        } else {
            DrawPhoneListScreen(pal, W, H);
        }
        DrawPhoneTopChrome(pal, W);
        DrawPhoneBottomAppBar(pal, W, H);
        if (phone_drawer_anim_.value > 0.005f) {
            DrawPhoneNavDrawer(pal, W, H);
        }
    } else {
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
        float bx = rx + 20.0f + dx;

        compose_send_rect_       = D2D1::RectF(bx, bar_y, bx + 68.0f,  bar_y + 34.0f); bx += 74.0f;
        compose_save_draft_rect_ = D2D1::RectF(bx, bar_y, bx + 88.0f,  bar_y + 34.0f); bx += 94.0f;
        compose_discard_rect_    = D2D1::RectF(bx, bar_y, bx + 70.0f,  bar_y + 34.0f); bx += 76.0f;
        compose_attach_rect_     = D2D1::RectF(bx, bar_y, bx + 86.0f,  bar_y + 34.0f); bx += 92.0f;
        compose_md_rect_         = D2D1::RectF(bx, bar_y, bx + 112.0f, bar_y + 34.0f); bx += 118.0f;
        compose_write_rect_      = D2D1::RectF(bx, bar_y, bx + 50.0f,  bar_y + 34.0f); bx += 56.0f;
        compose_preview_rect_    = D2D1::RectF(bx, bar_y, bx + 66.0f,  bar_y + 34.0f);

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

        std::wstring att_lbl = compose_attachments_.empty()
            ? L"Attach"
            : (L"Attach (" + std::to_wstring(compose_attachments_.size()) + L")");
        draw_flat_btn(compose_send_rect_, sending_ ? L"Sending..." : L"Send", true, false);
        draw_flat_btn(compose_save_draft_rect_, L"Save Draft", false, !active_draft_id_.empty());
        draw_flat_btn(compose_discard_rect_, L"Discard", false, false);
        draw_flat_btn(compose_attach_rect_, att_lbl.c_str(), false, !compose_attachments_.empty());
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
            if (accounts_.size() > 1) from_lbl += L"  (Click to switch)";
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

        compose_att_rects_.clear();
        float comp_att_off = 0.0f;
        if (!compose_attachments_.empty()) {
            comp_att_off = 40.0f;
            float ax = rx + 28.0f;
            float ay = kTopChromeH + 190.0f;
            float max_ax = rx + rw - 28.0f;
            for (const auto& att : compose_attachments_) {
                std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.bytes.size()) + L")  \x00D7";
                float cw_chip = std::clamp(22.0f + static_cast<float>(chip_txt.size()) * 6.8f, 88.0f, 250.0f);
                if (ax + cw_chip > max_ax && ax > rx + 28.0f) break;
                D2D1_RECT_F cr = D2D1::RectF(ax, ay, std::min(ax + cw_chip, max_ax), ay + 26.0f);
                compose_att_rects_.push_back(cr);
                bool hov = PtIn(cr, mouse_x_, mouse_y_);
                brush_->SetColor(hov ? HexColor(0xD83B01, 0.18f) : pal.list_selected);
                rt_->FillRectangle(cr, brush_);
                brush_->SetColor(hov ? HexColor(0xD83B01) : pal.accent);
                rt_->DrawRectangle(cr, brush_, 1.2f);
                brush_->SetColor(pal.text_primary);
                rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                    D2D1::RectF(cr.left + 8.0f, cr.top + 5.0f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
                ax = cr.right + 6.0f;
            }
            brush_->SetColor(pal.list_divider);
            rt_->FillRectangle(D2D1::RectF(rx + 28.0f, kTopChromeH + 222.0f, rx + rw - 28.0f, kTopChromeH + 223.0f), brush_);
        }

        if (compose_preview_) {
            D2D1_RECT_F prev_box = D2D1::RectF(rx + 28.0f, kTopChromeH + 194.0f + comp_att_off, rx + rw - 28.0f, H - 28.0f);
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

    // Sharp 0px Metro Attachment Chips Strip (click to download & save)
    read_att_rects_.clear();
    if (!active_attachments_.empty()) {
        float ax = content_x;
        float max_ax = content_x + content_w;
        for (const auto& att : active_attachments_) {
            std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.size_bytes) + L")";
            float cw_chip = std::clamp(22.0f + static_cast<float>(chip_txt.size()) * 6.8f, 92.0f, 260.0f);
            if (ax + cw_chip > max_ax && ax > content_x) break;
            D2D1_RECT_F cr = D2D1::RectF(ax, y, std::min(ax + cw_chip, max_ax), y + 28.0f);
            read_att_rects_.push_back({ att, cr });
            bool hov = PtIn(cr, mouse_x_, mouse_y_);
            brush_->SetColor(hov ? pal.accent : pal.list_bg);
            rt_->FillRectangle(cr, brush_);
            brush_->SetColor(hov ? pal.accent : pal.list_divider);
            rt_->DrawRectangle(cr, brush_, 1.2f);
            brush_->SetColor(hov ? HexColor(0xFFFFFF, alpha) : D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, alpha));
            rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                D2D1::RectF(cr.left + 8.0f, cr.top + 6.0f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
            ax = cr.right + 6.0f;
        }
        y += 38.0f;
    }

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

    push_btn(kAppBarPhone,    W - 264.0f, MetroIconKind::Phone, L"Phone", true);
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
    float fw = std::min(W, kFlyoutW);

    // Subtle dim scrim over app behind flyout
    brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.32f * p));
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, H), brush_);

    float fx = W - fw * p;
    D2D1_RECT_F panel = D2D1::RectF(fx, kTopChromeH, fx + fw, H);

    brush_->SetColor(pal.flyout_bg);
    rt_->FillRectangle(panel, brush_);
    brush_->SetColor(pal.flyout_border);
    rt_->FillRectangle(D2D1::RectF(fx, kTopChromeH, fx + 2.0f, H), brush_);

    // Iconic Windows 8 Settings Charm Header (Accent band + circular "←" back button + "Settings")
    brush_->SetColor(pal.accent);
    rt_->FillRectangle(D2D1::RectF(fx, kTopChromeH, fx + fw, kTopChromeH + 74.0f), brush_);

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

    rt_->DrawTextW(L"Settings", 8, tf_reading_h_, D2D1::RectF(fx + 66.0f, kTopChromeH + 18.0f, fx + fw - 16.0f, kTopChromeH + 60.0f), brush_);

    float y = kTopChromeH + 92.0f;

    // 1. Metro Accent Color Tiles
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Accent Color", 12, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + fw - 26.0f, y + 22.0f), brush_);
    y += 28.0f;

    float tile_step = std::min(48.0f, (fw - 52.0f) / static_cast<float>(kAccentPresetCount));
    float tile_sz = std::min(40.0f, tile_step - 6.0f);
    for (int i = 0; i < kAccentPresetCount; ++i) {
        float tx = fx + 26.0f + static_cast<float>(i) * tile_step;
        flyout_accent_rects_[i] = D2D1::RectF(tx, y, tx + tile_sz, y + tile_sz);
        brush_->SetColor(HexColor(kAccentPresets[i].primary));
        rt_->FillRectangle(flyout_accent_rects_[i], brush_);
        if (i == accent_idx_) {
            brush_->SetColor(HexColor(0xFFFFFF));
            rt_->DrawRectangle(D2D1::RectF(tx + 3.0f, y + 3.0f, tx + tile_sz - 3.0f, y + tile_sz - 3.0f), brush_, 2.0f);
            DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::Check, tx + tile_sz * 0.5f, y + tile_sz * 0.5f, 16.0f, 2.0f);
        }
    }
    y += 58.0f;

    // 2. Authentic Windows 8.1 Metro ToggleSwitch + Lumia Phone / Desktop Morph Button
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Dark Theme", 10, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + fw - 26.0f, y + 22.0f), brush_);
    y += 28.0f;

    flyout_dark_rect_ = D2D1::RectF(fx + 26.0f, y, fx + 76.0f, y + 19.0f);
    float sw = dark_switch_anim_.value;
    brush_->SetColor(dark_mode_ ? HexColor(0x767676) : HexColor(0xA6A6A6));
    rt_->DrawRectangle(D2D1::RectF(flyout_dark_rect_.left + 1.0f, flyout_dark_rect_.top + 1.0f,
                                   flyout_dark_rect_.right - 1.0f, flyout_dark_rect_.bottom - 1.0f), brush_, 2.0f);
    D2D1_RECT_F inner_track = D2D1::RectF(flyout_dark_rect_.left + 4.0f, flyout_dark_rect_.top + 4.0f,
                                          flyout_dark_rect_.right - 4.0f, flyout_dark_rect_.bottom - 4.0f);
    brush_->SetColor(LerpColor(dark_mode_ ? HexColor(0x4A4A4A) : HexColor(0xB5B5B5), pal.accent, sw));
    rt_->FillRectangle(inner_track, brush_);
    float thumb_x = flyout_dark_rect_.left + sw * 38.0f;
    brush_->SetColor(dark_mode_ ? HexColor(0xFFFFFF) : HexColor(0x1B1B1B));
    rt_->FillRectangle(D2D1::RectF(thumb_x, flyout_dark_rect_.top, thumb_x + 12.0f, flyout_dark_rect_.bottom), brush_);

    brush_->SetColor(pal.text_secondary);
    rt_->DrawTextW(dark_mode_ ? L"On" : L"Off", dark_mode_ ? 2 : 3, tf_sender_,
        D2D1::RectF(fx + 88.0f, y - 1.0f, fx + 132.0f, y + 21.0f), brush_);

    // Quick Lumia Phone <-> Desktop Window Morph button
    flyout_phone_rect_ = D2D1::RectF(fx + fw - 156.0f, y - 5.0f, fx + fw - 26.0f, y + 25.0f);
    bool hov_ph = PtIn(flyout_phone_rect_, mouse_x_, mouse_y_);
    brush_->SetColor(hov_ph ? pal.accent_hover : pal.list_hover);
    rt_->FillRectangle(flyout_phone_rect_, brush_);
    brush_->SetColor(pal.accent);
    rt_->DrawRectangle(flyout_phone_rect_, brush_, 1.5f);
    brush_->SetColor(hov_ph ? HexColor(0xFFFFFF) : pal.text_primary);
    const wchar_t* ph_lbl = IsPhoneMode() ? L"Desktop Mode" : L"Phone Mode";
    rt_->DrawTextW(ph_lbl, static_cast<UINT32>(wcslen(ph_lbl)), tf_btn_center_, flyout_phone_rect_, brush_);
    y += 40.0f;

    // 3. Multi-Account Manager + Configurable Auto-Refresh Cycle Control
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Accounts", 8, tf_sender_b_, D2D1::RectF(fx + 26.0f, y, fx + 124.0f, y + 22.0f), brush_);

    flyout_refresh_rect_ = D2D1::RectF(fx + fw - 178.0f, y - 3.0f, fx + fw - 26.0f, y + 23.0f);
    {
        bool hrf = PtIn(flyout_refresh_rect_, mouse_x_, mouse_y_);
        brush_->SetColor(hrf ? pal.accent_hover : pal.list_hover);
        rt_->FillRectangle(flyout_refresh_rect_, brush_);
        brush_->SetColor(pal.accent);
        rt_->DrawRectangle(flyout_refresh_rect_, brush_, 1.2f);
        std::wstring rf_lbl = L"Refresh: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(auto_refresh_minutes_);
        brush_->SetColor(hrf ? HexColor(0xFFFFFF) : pal.text_primary);
        rt_->DrawTextW(rf_lbl.c_str(), static_cast<UINT32>(rf_lbl.size()), tf_btn_center_, flyout_refresh_rect_, brush_);
    }
    y += 28.0f;

    flyout_add_toggle_rect_ = D2D1::RectF(fx + 26.0f, y, fx + 152.0f, y + 32.0f);
    brush_->SetColor(PtIn(flyout_add_toggle_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
    rt_->FillRectangle(flyout_add_toggle_rect_, brush_);
    brush_->SetColor(HexColor(0xFFFFFF));
    const wchar_t* add_txt = flyout_add_mode_ ? L"Back to List" : L"+ Add Account";
    rt_->DrawTextW(add_txt, static_cast<UINT32>(wcslen(add_txt)), tf_btn_center_, flyout_add_toggle_rect_, brush_);

    flyout_ms_oauth_rect_ = D2D1::RectF(fx + 160.0f, y, fx + fw - 108.0f, y + 32.0f);
    {
        bool hms = PtIn(flyout_ms_oauth_rect_, mouse_x_, mouse_y_);
        brush_->SetColor(hms ? HexColor(0x005A9E) : HexColor(0x0078D7));
        rt_->FillRectangle(flyout_ms_oauth_rect_, brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        const wchar_t* mstxt = oauth_in_progress_ ? L"Waiting..." : L"Outlook";
        rt_->DrawTextW(mstxt, static_cast<UINT32>(wcslen(mstxt)), tf_btn_center_, flyout_ms_oauth_rect_, brush_);
    }

    flyout_qr_rect_ = D2D1::RectF(fx + fw - 100.0f, y, fx + fw - 26.0f, y + 32.0f);
    {
        bool hqr = PtIn(flyout_qr_rect_, mouse_x_, mouse_y_);
        brush_->SetColor(hqr ? pal.accent : pal.list_bg);
        rt_->FillRectangle(flyout_qr_rect_, brush_);
        brush_->SetColor(pal.accent);
        rt_->DrawRectangle(flyout_qr_rect_, brush_, 1.5f);
        brush_->SetColor(hqr ? HexColor(0xFFFFFF) : pal.text_primary);
        rt_->DrawTextW(L"QR", 2, tf_btn_center_, flyout_qr_rect_, brush_);
    }
    y += 44.0f;

    flyout_remove_rects_.clear();
    if (!flyout_add_mode_) {
        for (const auto& acc : accounts_) {
            D2D1_RECT_F card = D2D1::RectF(fx + 26.0f, y, fx + fw - 26.0f, y + 48.0f);
            brush_->SetColor(pal.list_bg);
            rt_->FillRectangle(card, brush_);
            std::wstring em = Utf8ToW(acc.email.c_str());
            std::string host_meta = acc.imap_host;
            if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) host_meta += "  (OAuth 2.0)";
            std::wstring hs = Utf8ToW(host_meta.c_str());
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
                D2D1::RectF(fx + 26.0f, ly, fx + fw - 26.0f, ly + 18.0f), brush_);
            D2D1_RECT_F box = D2D1::RectF(fx + 26.0f, ly + 20.0f, fx + fw - 26.0f, ly + 48.0f);
            brush_->SetColor(pal.input_bg);
            rt_->FillRectangle(box, brush_);
            brush_->SetColor(pal.input_border);
            rt_->DrawRectangle(box, brush_, 1.5f);
        }

        float py = fy + 216.0f;
        flyout_proxy_rect_ = D2D1::RectF(fx + 26.0f, py, fx + fw - 26.0f, py + 26.0f);
        brush_->SetColor(pal.text_primary);
        rt_->DrawRectangle(D2D1::RectF(fx + 26.0f, py + 4.0f, fx + 44.0f, py + 22.0f), brush_, 1.5f);
        if (flyout_direct_proxy_) {
            brush_->SetColor(pal.accent);
            rt_->FillRectangle(D2D1::RectF(fx + 29.0f, py + 7.0f, fx + 41.0f, py + 19.0f), brush_);
        }
        brush_->SetColor(pal.text_primary);
        rt_->DrawTextW(L"Bypass system proxy (Direct)", 28, tf_caption_,
            D2D1::RectF(fx + 52.0f, py + 4.0f, fx + fw - 26.0f, py + 24.0f), brush_);

        flyout_save_rect_ = D2D1::RectF(fx + 26.0f, py + 38.0f, fx + 178.0f, py + 72.0f);
        brush_->SetColor(PtIn(flyout_save_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
        rt_->FillRectangle(flyout_save_rect_, brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        rt_->DrawTextW(L"Save & Connect", 14, tf_btn_center_, flyout_save_rect_, brush_);
    }

    // 4. Interface Era Switcher pinned at bottom of Settings Charm (2 compact rows: 4 + 3)
    float ey = H - 102.0f;
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(fx + 20.0f, ey - 8.0f, fx + fw - 20.0f, ey - 7.0f), brush_);
    brush_->SetColor(pal.text_primary);
    rt_->DrawTextW(L"Interface Era (Via Launcher & Exit)", 35, tf_caption_,
        D2D1::RectF(fx + 26.0f, ey - 1.0f, fx + fw - 26.0f, ey + 17.0f), brush_);
    auto saved_era = BurnMail::Windows::LoadPreferredEra();
    float usable_w = fw - 52.0f;
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        auto era = static_cast<BurnMail::Windows::UiEra>(i);
        int row = (i < 4) ? 0 : 1;
        int col = (i < 4) ? i : (i - 4);
        int cols = (row == 0) ? 4 : 3;
        float ew = (usable_w - static_cast<float>(cols - 1) * 4.0f) / static_cast<float>(cols);
        float ex = fx + 26.0f + static_cast<float>(col) * (ew + 4.0f);
        float ry = ey + 20.0f + static_cast<float>(row) * 32.0f;
        flyout_era_rects_[i] = D2D1::RectF(ex, ry, ex + ew, ry + 28.0f);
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
    if (IsPhoneMode()) {
        // Authentic Windows Phone 8.1 / W10M full-width top Accent Notification Banner!
        float th = 58.0f;
        float ty = kTopChromeH - th * (1.0f - p);
        rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, kTopChromeH, W, kTopChromeH + th + 2.0f), D2D1_ANTIALIAS_MODE_ALIASED);
        brush_->SetColor(pal.accent);
        rt_->FillRectangle(D2D1::RectF(0.0f, ty, W, ty + th), brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        rt_->DrawTextW(toast_title_.c_str(), static_cast<UINT32>(toast_title_.size()), tf_sender_b_,
            D2D1::RectF(16.0f, ty + 8.0f, W - 16.0f, ty + 28.0f), brush_);
        brush_->SetColor(HexColor(0xFFFFFF, 0.88f));
        rt_->DrawTextW(toast_body_.c_str(), static_cast<UINT32>(toast_body_.size()), tf_caption_,
            D2D1::RectF(16.0f, ty + 30.0f, W - 16.0f, ty + th - 6.0f), brush_);
        rt_->PopAxisAlignedClip();
        return;
    }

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

// ============================================================================
// Responsive Windows Phone 8.1 / Windows 10 Mobile Mode (client_w_ < 600 dip)
// ============================================================================

void MetroApp::SetPhoneView(PhoneView view, bool forward) {
    phone_view_ = view;
    phone_page_dir_ = forward ? 1.0f : -1.0f;
    phone_page_anim_.Restart(0.0f, 1.0f, 0.32f);
    SetPhoneAppBarExpanded(false);
    if (view == PhoneView::List) {
        compose_open_ = false;
        OpenInlineReply(false);
    }
    LayoutNativeControls();
    EnsureAnimTimer();
}

void MetroApp::SetPhoneDrawerOpen(bool open) {
    phone_drawer_open_ = open;
    if (open) SetPhoneAppBarExpanded(false);
    phone_drawer_anim_.AnimateTo(open ? 1.0f : 0.0f, 0.28f);
    LayoutNativeControls();
    EnsureAnimTimer();
}

void MetroApp::SetPhoneAppBarExpanded(bool expanded) {
    phone_appbar_expanded_ = expanded;
    phone_appbar_anim_.AnimateTo(expanded ? 1.0f : 0.0f, 0.24f);
    LayoutNativeControls();
    EnsureAnimTimer();
}

void MetroApp::TogglePhoneWindowSize() {
    if (!hwnd_) return;
    if (IsZoomed(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    if (IsPhoneMode()) {
        int tw = static_cast<int>(std::round(std::max(960.0f, saved_desktop_w_) * dpi_scale_));
        int th = static_cast<int>(std::round(std::max(680.0f, saved_desktop_h_) * dpi_scale_));
        SetWindowPos(hwnd_, nullptr, 0, 0, tw, th, SWP_NOMOVE | SWP_NOZORDER);
    } else {
        saved_desktop_w_ = client_w_;
        saved_desktop_h_ = client_h_;
        int pw = static_cast<int>(std::round(412.0f * dpi_scale_));
        int ph = static_cast<int>(std::round(760.0f * dpi_scale_));
        SetWindowPos(hwnd_, nullptr, 0, 0, pw, ph, SWP_NOMOVE | SWP_NOZORDER);
    }
}

void MetroApp::DrawPhoneTopChrome(const MetroPalette& pal, float W) {
    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, W, kTopChromeH), brush_);

    // Top-left Back arrow inside Reading/Compose sub-screens
    float title_x = 16.0f;
    if (phone_view_ != PhoneView::List && !phone_drawer_open_ && !flyout_open_) {
        phone_back_rect_ = D2D1::RectF(4.0f, 2.0f, 38.0f, kTopChromeH - 2.0f);
        bool hov_bk = PtIn(phone_back_rect_, mouse_x_, mouse_y_);
        if (hov_bk) {
            brush_->SetColor(pal.list_hover);
            rt_->FillRectangle(phone_back_rect_, brush_);
        }
        brush_->SetColor(hov_bk ? pal.accent : pal.text_primary);
        DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::BackArrow, 21.0f, kTopChromeH * 0.5f, 14.0f, 1.8f);
        title_x = 44.0f;
    } else {
        phone_back_rect_ = {};
    }

    // Clean BurnMail header + status
    std::wstring hdr = L"BurnMail  ·  " + status_text_;
    brush_->SetColor(pal.accent);
    rt_->DrawTextW(hdr.c_str(), static_cast<UINT32>(hdr.size()), tf_wp_app_hdr_,
        D2D1::RectF(title_x, 8.5f, W - 142.0f, kTopChromeH), brush_);

    // Sharp Windows caption buttons
    float bw = 46.0f;
    cap_close_rect_ = D2D1::RectF(W - bw, 0.0f, W, kTopChromeH);
    cap_max_rect_   = D2D1::RectF(W - bw * 2.0f, 0.0f, W - bw, kTopChromeH);
    cap_min_rect_   = D2D1::RectF(W - bw * 3.0f, 0.0f, W - bw * 2.0f, kTopChromeH);

    if (hover_cap_btn_ == 0) { brush_->SetColor(pal.list_hover); rt_->FillRectangle(cap_min_rect_, brush_); }
    {
        float cx = (cap_min_rect_.left + cap_min_rect_.right) * 0.5f, cy = kTopChromeH * 0.5f;
        brush_->SetColor(pal.text_primary);
        rt_->DrawLine(D2D1::Point2F(cx - 5.0f, cy), D2D1::Point2F(cx + 5.0f, cy), brush_, 1.2f);
    }
    if (hover_cap_btn_ == 1) { brush_->SetColor(pal.list_hover); rt_->FillRectangle(cap_max_rect_, brush_); }
    {
        float cx = (cap_max_rect_.left + cap_max_rect_.right) * 0.5f, cy = kTopChromeH * 0.5f;
        brush_->SetColor(pal.text_primary);
        rt_->DrawRectangle(D2D1::RectF(cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f), brush_, 1.1f);
    }
    if (hover_cap_btn_ == 2) { brush_->SetColor(HexColor(0xE81123)); rt_->FillRectangle(cap_close_rect_, brush_); }
    {
        float cx = (cap_close_rect_.left + cap_close_rect_.right) * 0.5f, cy = kTopChromeH * 0.5f;
        brush_->SetColor(hover_cap_btn_ == 2 ? HexColor(0xFFFFFF) : pal.text_primary);
        rt_->DrawLine(D2D1::Point2F(cx - 5.0f, cy - 5.0f), D2D1::Point2F(cx + 5.0f, cy + 5.0f), brush_, 1.25f);
        rt_->DrawLine(D2D1::Point2F(cx + 5.0f, cy - 5.0f), D2D1::Point2F(cx - 5.0f, cy + 5.0f), brush_, 1.25f);
    }
}

void MetroApp::DrawPhoneListScreen(const MetroPalette& pal, float W, float H) {
    float content_bot = H - kPhoneAppBarH;
    float slide_x = (1.0f - phone_page_anim_.value) * (-36.0f * phone_page_dir_);
    float page_a = phone_page_anim_.value;

    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, content_bot), brush_);

    if (syncing_) {
        DrawMetroSyncDots(pal, 12.0f, kTopChromeH + 2.0f, W - 24.0f);
    }

    // 1. Folder Eyebrow ("All Inboxes ▾") — taps open Windows 10 Mobile Folders Drawer
    std::wstring folder_hdr = active_nav_.label + L"  ▾";
    phone_folder_hdr_rect_ = D2D1::RectF(16.0f, kTopChromeH + 8.0f, W - 16.0f, kTopChromeH + 30.0f);
    bool hov_fh = PtIn(phone_folder_hdr_rect_, mouse_x_, mouse_y_);
    brush_->SetColor(hov_fh ? pal.accent_hover : pal.text_secondary);
    rt_->DrawTextW(folder_hdr.c_str(), static_cast<UINT32>(folder_hdr.size()), tf_wp_app_hdr_,
        D2D1::RectF(18.0f + slide_x * 0.4f, kTopChromeH + 10.0f, W - 16.0f, kTopChromeH + 28.0f), brush_);

    // 2. Windows Phone Giant Horizontal Pivot ("All   Unread   Flagged")
    //    Header glides with WP8.1 parallax (0.55x of content slide)!
    float pivot_hdr_dx = (1.0f - phone_pivot_anim_.value) * (28.0f * phone_pivot_dir_);
    const wchar_t* wp_pivots[3] = { L"All", L"Unread", L"Flagged" };
    const float wp_widths[3]    = { 64.0f, 144.0f, 156.0f };
    float px = 16.0f + slide_x * 0.6f + pivot_hdr_dx;
    float py = kTopChromeH + 26.0f;

    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, py, W, py + 56.0f), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < 3; ++i) {
        filter_rects_[i] = D2D1::RectF(px, py, px + wp_widths[i], py + 52.0f);
        bool active = (static_cast<int>(filter_) == i);
        bool hov    = PtIn(filter_rects_[i], mouse_x_, mouse_y_);
        float ta = active ? 1.0f : (hov ? 0.62f : 0.30f);
        brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, ta * page_a));
        rt_->DrawTextW(wp_pivots[i], static_cast<UINT32>(wcslen(wp_pivots[i])), tf_wp_pivot_, filter_rects_[i], brush_);
        px += wp_widths[i] + 14.0f;
    }
    rt_->PopAxisAlignedClip();

    // Optional clean WP Search Box when Search toggled
    float items_top = kTopChromeH + 88.0f;
    if (phone_search_open_) {
        D2D1_RECT_F sbox = D2D1::RectF(18.0f, kTopChromeH + 88.0f, W - 18.0f, kTopChromeH + 120.0f);
        brush_->SetColor(pal.input_bg);
        rt_->FillRectangle(sbox, brush_);
        brush_->SetColor(GetFocus() == edit_search_ ? pal.accent : pal.input_border);
        rt_->DrawRectangle(sbox, brush_, 2.0f);
        items_top = kTopChromeH + 130.0f;
    }

    // 3. Full-width Lumia Message List with WP8.1 Pivot Horizontal Glide + Staggered Enter
    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, items_top, W, content_bot), D2D1_ANTIALIAS_MODE_ALIASED);

    if (messages_.empty()) {
        brush_->SetColor(pal.text_muted);
        const wchar_t* empty_txt = accounts_.empty() ? L"No accounts yet — tap •••" : L"No messages in this folder";
        rt_->DrawTextW(empty_txt, static_cast<UINT32>(wcslen(empty_txt)), tf_section_,
            D2D1::RectF(18.0f, items_top + 40.0f, W - 18.0f, items_top + 92.0f), brush_);
    }

    float base_t = list_enter_anim_.elapsed / std::max(0.01f, list_enter_anim_.duration);
    float pivot_dx = (1.0f - phone_pivot_anim_.value) * (64.0f * phone_pivot_dir_);
    bool show_badge = active_nav_.is_unified && accounts_.size() > 1;

    for (size_t i = 0; i < messages_.size(); ++i) {
        float y = items_top + static_cast<float>(i) * kMsgRowH - list_scroll_.pos;
        if (y + kMsgRowH < items_top || y > content_bot) continue;

        float stagger = std::min(static_cast<float>(i), 8.0f) * 0.045f;
        float item_p = EaseMetroOut(std::clamp((base_t - stagger) / std::max(0.15f, 1.0f - stagger), 0.0f, 1.0f));
        float dx = slide_x + pivot_dx + (1.0f - item_p) * 44.0f;

        const auto& m = messages_[i];
        bool unread  = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;
        bool hov     = (static_cast<int>(i) == hover_msg_idx_);
        bool pressed = (pressed_kind_ == 2 && pressed_idx_ == static_cast<int>(i));

        D2D1_RECT_F row_r = D2D1::RectF(dx, y, W + dx, y + kMsgRowH);

        D2D1::Matrix3x2F old_xf;
        rt_->GetTransform(&old_xf);
        if (pressed) {
            float s = press_scale_anim_.value;
            rt_->SetTransform(D2D1::Matrix3x2F::Scale(s, s, D2D1::Point2F(W * 0.5f, y + kMsgRowH * 0.5f)));
        }

        if (hov) {
            brush_->SetColor(pal.list_hover);
            rt_->FillRectangle(row_r, brush_);
        }

        // Lumia bold 4px left accent unread strip
        if (unread) {
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p * page_a));
            rt_->FillRectangle(D2D1::RectF(row_r.left, row_r.top + 8.0f, row_r.left + 4.0f, row_r.bottom - 8.0f), brush_);
        }

        std::wstring sender = Utf8ToW(m.from_name.empty() ? m.from_email.c_str() : m.from_name.c_str());
        std::wstring date_s = FormatDateShort(m.date_ms);
        std::wstring subj   = Utf8ToW(m.subject.c_str());
        std::wstring snip   = Utf8ToW(m.snippet.c_str());

        brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, item_p * page_a));
        rt_->DrawTextW(sender.c_str(), static_cast<UINT32>(sender.size()), unread ? tf_sender_b_ : tf_sender_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 10.0f, row_r.right - 102.0f, row_r.top + 30.0f), brush_);

        if (starred) {
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p * page_a));
            DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::StarFilled, row_r.right - 92.0f, row_r.top + 19.0f, 11.0f);
        }

        brush_->SetColor(D2D1::ColorF(unread ? pal.accent.r : pal.text_muted.r,
                                      unread ? pal.accent.g : pal.text_muted.g,
                                      unread ? pal.accent.b : pal.text_muted.b, item_p * page_a));
        rt_->DrawTextW(date_s.c_str(), static_cast<UINT32>(date_s.size()), tf_caption_,
            D2D1::RectF(row_r.right - 82.0f, row_r.top + 12.0f, row_r.right - 14.0f, row_r.top + 28.0f), brush_);

        brush_->SetColor(unread
            ? D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p * page_a)
            : D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, item_p * page_a * 0.9f));
        rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), unread ? tf_sender_b_ : tf_subject_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 32.0f, row_r.right - 14.0f, row_r.top + 52.0f), brush_);

        brush_->SetColor(D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, item_p * page_a));
        rt_->DrawTextW(snip.c_str(), static_cast<UINT32>(snip.size()), tf_snippet_,
            D2D1::RectF(row_r.left + 16.0f, row_r.top + 54.0f, row_r.right - 14.0f, row_r.top + 72.0f), brush_);

        if (show_badge) {
            std::wstring b = Utf8ToW(EmailForAccountId(m.account_id).c_str());
            brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, item_p * page_a * 0.72f));
            rt_->DrawTextW(b.c_str(), static_cast<UINT32>(b.size()), tf_caption_,
                D2D1::RectF(row_r.left + 16.0f, row_r.top + 70.0f, row_r.right - 14.0f, row_r.top + 86.0f), brush_);
        }

        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(row_r.left + 16.0f, row_r.bottom - 1.0f, row_r.right - 16.0f, row_r.bottom), brush_);
        rt_->SetTransform(old_xf);
    }

    float total_h = static_cast<float>(messages_.size()) * kMsgRowH + 24.0f;
    list_scroll_.Clamp(std::max(0.0f, total_h - (content_bot - items_top)));
    rt_->PopAxisAlignedClip();
}

void MetroApp::DrawPhoneReadingScreen(const MetroPalette& pal, float W, float H) {
    float content_bot = H - kPhoneAppBarH;
    float dx = (1.0f - phone_page_anim_.value) * (48.0f * phone_page_dir_);
    float a  = phone_page_anim_.value;

    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, content_bot), brush_);

    float cx = 16.0f + dx;
    float cw = std::max(180.0f, W - 32.0f);
    float y  = kTopChromeH + 10.0f;

    // Giant Lumia Segoe UI Light subject
    std::wstring subj = Utf8ToW(active_msg_.subject.c_str());
    brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, a));
    rt_->DrawTextW(subj.c_str(), static_cast<UINT32>(subj.size()), tf_reading_h_,
        D2D1::RectF(cx, y, cx + cw, y + 66.0f), brush_);
    y += 52.0f;

    // Square Metro Accent Avatar + Sender + Timestamp
    brush_->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, a));
    D2D1_RECT_F av = D2D1::RectF(cx, y, cx + 38.0f, y + 38.0f);
    rt_->FillRectangle(av, brush_);
    std::wstring init = InitialsFor(active_msg_.from_name.empty() ? active_msg_.from_email : active_msg_.from_name);
    brush_->SetColor(HexColor(0xFFFFFF, a));
    rt_->DrawTextW(init.c_str(), static_cast<UINT32>(init.size()), tf_avatar_, av, brush_);

    std::wstring fname = Utf8ToW(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    std::wstring fmail = Utf8ToW(active_msg_.from_email.c_str());
    std::wstring dstr  = FormatDateShort(active_msg_.date_ms);

    brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, a));
    rt_->DrawTextW(fname.c_str(), static_cast<UINT32>(fname.size()), tf_sender_b_,
        D2D1::RectF(cx + 48.0f, y + 1.0f, cx + cw - 80.0f, y + 21.0f), brush_);
    brush_->SetColor(D2D1::ColorF(pal.text_muted.r, pal.text_muted.g, pal.text_muted.b, a));
    rt_->DrawTextW(fmail.c_str(), static_cast<UINT32>(fmail.size()), tf_caption_,
        D2D1::RectF(cx + 48.0f, y + 21.0f, cx + cw - 80.0f, y + 38.0f), brush_);
    rt_->DrawTextW(dstr.c_str(), static_cast<UINT32>(dstr.size()), tf_caption_,
        D2D1::RectF(cx + cw - 78.0f, y + 4.0f, cx + cw, y + 22.0f), brush_);
    y += 48.0f;

    // Phone Attachment Chips Strip
    read_att_rects_.clear();
    if (!active_attachments_.empty()) {
        float ax = cx;
        float max_ax = cx + cw;
        for (const auto& att : active_attachments_) {
            std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.size_bytes) + L")";
            float cw_chip = std::clamp(20.0f + static_cast<float>(chip_txt.size()) * 6.5f, 84.0f, cw);
            if (ax + cw_chip > max_ax && ax > cx) break;
            D2D1_RECT_F cr = D2D1::RectF(ax, y, std::min(ax + cw_chip, max_ax), y + 26.0f);
            read_att_rects_.push_back({ att, cr });
            bool hov = PtIn(cr, mouse_x_, mouse_y_);
            brush_->SetColor(hov ? pal.accent : pal.list_bg);
            rt_->FillRectangle(cr, brush_);
            brush_->SetColor(hov ? pal.accent : pal.list_divider);
            rt_->DrawRectangle(cr, brush_, 1.2f);
            brush_->SetColor(hov ? HexColor(0xFFFFFF, a) : D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, a));
            rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                D2D1::RectF(cr.left + 8.0f, cr.top + 5.0f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
            ax = cr.right + 6.0f;
        }
        y += 36.0f;
    }

    // Collapsible Inline Quick Reply card
    if (inline_reply_anim_.value > 0.01f) {
        float rh = 136.0f * inline_reply_anim_.value;
        D2D1_RECT_F card = D2D1::RectF(cx, y, cx + cw, y + rh);
        brush_->SetColor(pal.list_bg);
        rt_->FillRectangle(card, brush_);
        brush_->SetColor(pal.accent);
        rt_->DrawRectangle(card, brush_, 2.0f);
        if (inline_reply_anim_.value > 0.5f) {
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(L"Quick reply (Markdown)", 22, tf_caption_,
                D2D1::RectF(card.left + 8.0f, card.top + 8.0f, card.right - 140.0f, card.top + 26.0f), brush_);
            inline_send_rect_    = D2D1::RectF(card.right - 134.0f, card.top + 5.0f, card.right - 72.0f, card.top + 29.0f);
            inline_discard_rect_ = D2D1::RectF(card.right - 66.0f,  card.top + 5.0f, card.right - 6.0f,  card.top + 29.0f);
            brush_->SetColor(PtIn(inline_send_rect_, mouse_x_, mouse_y_) ? pal.accent_hover : pal.accent);
            rt_->FillRectangle(inline_send_rect_, brush_);
            brush_->SetColor(HexColor(0xFFFFFF));
            rt_->DrawTextW(L"Send", 4, tf_btn_center_, inline_send_rect_, brush_);
            brush_->SetColor(PtIn(inline_discard_rect_, mouse_x_, mouse_y_) ? pal.list_hover : pal.reading_bg);
            rt_->FillRectangle(inline_discard_rect_, brush_);
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(L"Discard", 7, tf_btn_center_, inline_discard_rect_, brush_);
        }
        y += rh + 10.0f;
    }

    // Full-width Direct2D litehtml reading surface
    html_area_rect_ = D2D1::RectF(cx, y, cx + cw, content_bot - 10.0f);
    brush_->SetColor(D2D1::ColorF(pal.paper_bg.r, pal.paper_bg.g, pal.paper_bg.b, a));
    rt_->FillRectangle(html_area_rect_, brush_);
    brush_->SetColor(pal.list_divider);
    rt_->DrawRectangle(html_area_rect_, brush_, 1.0f);

    html_canvas_.Draw(
        rt_, brush_,
        html_area_rect_.left + 12.0f, html_area_rect_.top + 10.0f,
        html_area_rect_.left + 1.0f,  html_area_rect_.top + 1.0f,
        html_area_rect_.right - 1.0f, html_area_rect_.bottom - 1.0f,
        reading_scroll_.pos, a
    );
    reading_scroll_.Clamp(std::max(0.0f, html_canvas_.ContentHeight() - (html_area_rect_.bottom - html_area_rect_.top) + 28.0f));
}

void MetroApp::DrawPhoneComposeScreen(const MetroPalette& pal, float W, float H) {
    float content_bot = H - kPhoneAppBarH;
    float dx = (1.0f - phone_page_anim_.value) * (42.0f * phone_page_dir_);
    float a  = phone_page_anim_.value;

    brush_->SetColor(pal.reading_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, content_bot), brush_);

    // Giant WP compose header + Attach button
    brush_->SetColor(D2D1::ColorF(pal.text_primary.r, pal.text_primary.g, pal.text_primary.b, a));
    rt_->DrawTextW(L"New Mail", 8, tf_page_title_, D2D1::RectF(16.0f + dx, kTopChromeH + 4.0f, W - 116.0f, kTopChromeH + 42.0f), brush_);

    compose_attach_rect_ = D2D1::RectF(W - 108.0f, kTopChromeH + 10.0f, W - 16.0f, kTopChromeH + 36.0f);
    {
        bool hatt = PtIn(compose_attach_rect_, mouse_x_, mouse_y_);
        brush_->SetColor(hatt ? pal.accent_hover : (!compose_attachments_.empty() ? pal.list_selected : pal.list_bg));
        rt_->FillRectangle(compose_attach_rect_, brush_);
        brush_->SetColor(pal.accent);
        rt_->DrawRectangle(compose_attach_rect_, brush_, 1.2f);
        std::wstring albl = compose_attachments_.empty()
            ? L"Attach"
            : (L"Attach (" + std::to_wstring(compose_attachments_.size()) + L")");
        brush_->SetColor(hatt ? HexColor(0xFFFFFF) : pal.text_primary);
        rt_->DrawTextW(albl.c_str(), static_cast<UINT32>(albl.size()), tf_btn_center_, compose_attach_rect_, brush_);
    }

    // From row (tap to switch account)
    brush_->SetColor(pal.text_muted);
    rt_->DrawTextW(L"From", 4, tf_caption_, D2D1::RectF(18.0f, kTopChromeH + 48.0f, 58.0f, kTopChromeH + 68.0f), brush_);
    if (!accounts_.empty()) {
        compose_from_rect_ = D2D1::RectF(62.0f, kTopChromeH + 44.0f, W - 18.0f, kTopChromeH + 70.0f);
        if (PtIn(compose_from_rect_, mouse_x_, mouse_y_) && accounts_.size() > 1) {
            brush_->SetColor(pal.list_hover);
            rt_->FillRectangle(compose_from_rect_, brush_);
        }
        std::wstring fl = Utf8ToW(accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))].email.c_str());
        brush_->SetColor(pal.text_primary);
        rt_->DrawTextW(fl.c_str(), static_cast<UINT32>(fl.size()), tf_caption_,
            D2D1::RectF(64.0f, kTopChromeH + 48.0f, W - 20.0f, kTopChromeH + 68.0f), brush_);
    }
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(18.0f, kTopChromeH + 72.0f, W - 18.0f, kTopChromeH + 73.0f), brush_);

    brush_->SetColor(pal.text_muted);
    rt_->DrawTextW(L"To", 2, tf_caption_, D2D1::RectF(18.0f, kTopChromeH + 84.0f, 58.0f, kTopChromeH + 104.0f), brush_);
    brush_->SetColor(pal.list_divider);
    rt_->FillRectangle(D2D1::RectF(18.0f, kTopChromeH + 108.0f, W - 18.0f, kTopChromeH + 109.0f), brush_);
    rt_->FillRectangle(D2D1::RectF(18.0f, kTopChromeH + 148.0f, W - 18.0f, kTopChromeH + 149.0f), brush_);

    compose_att_rects_.clear();
    float p_comp_att_off = 0.0f;
    if (!compose_attachments_.empty()) {
        p_comp_att_off = 36.0f;
        float ax = 18.0f;
        float ay = kTopChromeH + 154.0f;
        float max_ax = W - 18.0f;
        for (const auto& att : compose_attachments_) {
            std::wstring chip_txt = Utf8ToW(att.filename.c_str()) + L" (" + BurnMail::UiCommon::FormatByteSizeW(att.bytes.size()) + L")  \x00D7";
            float cw_chip = std::clamp(20.0f + static_cast<float>(chip_txt.size()) * 6.5f, 84.0f, max_ax - 18.0f);
            if (ax + cw_chip > max_ax && ax > 18.0f) break;
            D2D1_RECT_F cr = D2D1::RectF(ax, ay, std::min(ax + cw_chip, max_ax), ay + 24.0f);
            compose_att_rects_.push_back(cr);
            bool hov = PtIn(cr, mouse_x_, mouse_y_);
            brush_->SetColor(hov ? HexColor(0xD83B01, 0.18f) : pal.list_selected);
            rt_->FillRectangle(cr, brush_);
            brush_->SetColor(hov ? HexColor(0xD83B01) : pal.accent);
            rt_->DrawRectangle(cr, brush_, 1.2f);
            brush_->SetColor(pal.text_primary);
            rt_->DrawTextW(chip_txt.c_str(), static_cast<UINT32>(chip_txt.size()), tf_caption_,
                D2D1::RectF(cr.left + 8.0f, cr.top + 4.0f, cr.right - 6.0f, cr.bottom - 2.0f), brush_);
            ax = cr.right + 6.0f;
        }
        brush_->SetColor(pal.list_divider);
        rt_->FillRectangle(D2D1::RectF(18.0f, kTopChromeH + 184.0f, W - 18.0f, kTopChromeH + 185.0f), brush_);
    }

    if (compose_preview_) {
        D2D1_RECT_F pbox = D2D1::RectF(18.0f, kTopChromeH + 158.0f + p_comp_att_off, W - 18.0f, content_bot - 10.0f);
        brush_->SetColor(pal.paper_bg);
        rt_->FillRectangle(pbox, brush_);
        brush_->SetColor(pal.list_divider);
        rt_->DrawRectangle(pbox, brush_, 1.0f);
        preview_canvas_.Draw(rt_, brush_, pbox.left + 12.0f, pbox.top + 10.0f,
            pbox.left + 2.0f, pbox.top + 2.0f, pbox.right - 2.0f, pbox.bottom - 2.0f,
            reading_scroll_.pos, a);
        reading_scroll_.Clamp(std::max(0.0f, preview_canvas_.ContentHeight() - (pbox.bottom - pbox.top) + 28.0f));
    }
}

void MetroApp::DrawPhoneBottomAppBar(const MetroPalette& pal, float W, float H) {
    float exp = phone_appbar_anim_.value;
    float bar_h = kPhoneAppBarH + (kPhoneAppBarOpenH - kPhoneAppBarH) * exp;
    float top = H - bar_h;

    if (exp > 0.02f) {
        brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.28f * exp));
        rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, top), brush_);
    }

    // Authentic Windows Phone 8.1 dark/accent bottom command bar!
    brush_->SetColor(pal.appbar_bg);
    rt_->FillRectangle(D2D1::RectF(0.0f, top, W, H), brush_);
    brush_->SetColor(pal.accent);
    rt_->FillRectangle(D2D1::RectF(0.0f, top, W, top + 2.0f), brush_);

    phone_appbar_buttons_.clear();
    bool seen    = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;

    struct WpBtnSpec { int id; MetroIconKind icon; const wchar_t* label; bool en; };
    WpBtnSpec specs[4]{};
    if (phone_view_ == PhoneView::Compose) {
        specs[0] = { kWpActSend,    MetroIconKind::Check,    L"Send",     !sending_ && !accounts_.empty() };
        specs[1] = { kWpActDiscard, MetroIconKind::Close,    L"Discard",  true };
        specs[2] = { kWpActFormat,  MetroIconKind::MailOpen, compose_markdown_ ? L"Markdown" : L"Plain", true };
        specs[3] = { kWpActPreview, MetroIconKind::Eye,      compose_preview_ ? L"Write" : L"Preview", true };
    } else if (phone_view_ == PhoneView::Reading && has_active_msg_) {
        specs[0] = { kWpActBack,  MetroIconKind::BackArrow, L"Back",   true };
        specs[1] = { kWpActReply, MetroIconKind::Reply,     L"Reply",  true };
        specs[2] = { kWpActRead,  seen ? MetroIconKind::MailClosed : MetroIconKind::MailOpen, seen ? L"Unread" : L"Read", true };
        specs[3] = { kWpActStar,  starred ? MetroIconKind::StarFilled : MetroIconKind::StarOutline, starred ? L"Unflag" : L"Flag", true };
    } else {
        specs[0] = { kWpActNew,     MetroIconKind::Plus,      L"New",     true };
        specs[1] = { kWpActSync,    MetroIconKind::Sync,      L"Sync",    true };
        specs[2] = { kWpActSearch,  MetroIconKind::Search,    L"Search",  true };
        specs[3] = { kWpActFolders, MetroIconKind::Hamburger, L"Folders", true };
    }

    // Center the 4 classic WP8.1 circular outline icons nicely, leaving room on the right for "•••"
    float usable_w = W - 46.0f;
    float spacing = std::min(74.0f, usable_w / 4.0f);
    float total_w = spacing * 4.0f;
    float start_x = std::max(8.0f, (usable_w - total_w) * 0.5f);

    for (int i = 0; i < 4; ++i) {
        float bx = start_x + static_cast<float>(i) * spacing;
        D2D1_RECT_F r = D2D1::RectF(bx, top + 6.0f, bx + spacing, top + 52.0f + exp * 16.0f);
        phone_appbar_buttons_.push_back({ specs[i].id, r, specs[i].icon, specs[i].label, specs[i].en });

        float cx = bx + spacing * 0.5f;
        float cy = top + 28.0f;
        bool hov = (hover_phone_btn_id_ == specs[i].id && specs[i].en);
        float a = specs[i].en ? 1.0f : 0.35f;

        if (hov) {
            brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f));
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 18.0f, 18.0f), brush_);
        }
        // Classic 34px Windows Phone circular ring + centered vector glyph!
        brush_->SetColor(D2D1::ColorF(pal.appbar_fg.r, pal.appbar_fg.g, pal.appbar_fg.b, a));
        rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 16.5f, 16.5f), brush_, 1.7f);
        DrawMetroIcon(d2d_factory_, rt_, brush_, specs[i].icon, cx, cy, 15.0f, 1.7f);

        if (exp > 0.15f) {
            brush_->SetColor(D2D1::ColorF(pal.appbar_fg.r, pal.appbar_fg.g, pal.appbar_fg.b, a * exp));
            rt_->DrawTextW(specs[i].label, static_cast<UINT32>(wcslen(specs[i].label)), tf_appbar_lbl_,
                D2D1::RectF(bx, top + 49.0f, bx + spacing, top + 66.0f), brush_);
        }
    }

    // Far-right classic WP8.1 "•••" AppBar expand trigger
    phone_ellipsis_rect_ = D2D1::RectF(W - 44.0f, top + 2.0f, W - 4.0f, top + 50.0f);
    if (PtIn(phone_ellipsis_rect_, mouse_x_, mouse_y_)) {
        brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
        rt_->FillRectangle(phone_ellipsis_rect_, brush_);
    }
    brush_->SetColor(pal.appbar_fg);
    DrawMetroIcon(d2d_factory_, rt_, brush_, MetroIconKind::Ellipsis, W - 24.0f, top + 24.0f, 16.0f);

    // Expanded WP8.1 lowercase AppBar drawer menu items
    phone_menu_items_.clear();
    if (exp > 0.25f) {
        float my = top + 76.0f;
        struct WpMenu { int id; const wchar_t* text; };
        WpMenu menus[3] = {
            { kWpMenuTheme,    dark_mode_ ? L"Switch to Light Theme" : L"Switch to Dark Theme" },
            { kWpMenuSettings, L"Settings & Accounts" },
            { kWpMenuDesktop,  L"Switch to Desktop Layout" }
        };
        for (int i = 0; i < 3; ++i) {
            D2D1_RECT_F mr = D2D1::RectF(0.0f, my, W, my + 40.0f);
            phone_menu_items_.push_back({ menus[i].id, mr, MetroIconKind::None, menus[i].text, true });
            bool hov = (hover_phone_btn_id_ == menus[i].id);
            if (hov) {
                brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
                rt_->FillRectangle(mr, brush_);
            }
            brush_->SetColor(D2D1::ColorF(pal.appbar_fg.r, pal.appbar_fg.g, pal.appbar_fg.b, exp));
            rt_->DrawTextW(menus[i].text, static_cast<UINT32>(wcslen(menus[i].text)), tf_wp_menu_,
                D2D1::RectF(20.0f, my + 8.0f, W - 20.0f, my + 38.0f), brush_);
            my += 40.0f;
        }
    }
}

void MetroApp::DrawPhoneNavDrawer(const MetroPalette& pal, float W, float H) {
    float p = phone_drawer_anim_.value;
    float dw = std::min(280.0f, W - 52.0f);
    float dx = -dw * (1.0f - p);

    // Dim scrim
    brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.42f * p));
    rt_->FillRectangle(D2D1::RectF(0.0f, kTopChromeH, W, H), brush_);

    rt_->PushAxisAlignedClip(D2D1::RectF(0.0f, kTopChromeH, std::max(0.0f, dx + dw), H), D2D1_ANTIALIAS_MODE_ALIASED);
    brush_->SetColor(pal.nav_bg);
    rt_->FillRectangle(D2D1::RectF(dx, kTopChromeH, dx + dw, H), brush_);

    // Header
    brush_->SetColor(pal.nav_text);
    rt_->DrawTextW(L"BurnMail", 8, tf_page_title_, D2D1::RectF(dx + 18.0f, kTopChromeH + 10.0f, dx + dw - 16.0f, kTopChromeH + 54.0f), brush_);

    float list_top = kTopChromeH + 64.0f;
    float list_bot = H - 56.0f;
    float y = list_top - nav_scroll_.pos;

    rt_->PushAxisAlignedClip(D2D1::RectF(dx, list_top, dx + dw, list_bot), D2D1_ANTIALIAS_MODE_ALIASED);
    int selected_i = -1;
    for (size_t i = 0; i < nav_items_.size(); ++i) {
        auto& item = nav_items_[i];
        float row_h = item.is_account ? 34.0f : 38.0f;
        item.rect = D2D1::RectF(dx, y, dx + dw, y + row_h);
        bool sel = (item.is_unified && active_nav_.is_unified)
                || (!item.is_unified && !active_nav_.is_unified && !item.is_account
                    && item.account_id == active_nav_.account_id && item.folder_id == active_nav_.folder_id);
        if (sel) selected_i = static_cast<int>(i);
        y += row_h + (item.is_unified ? 8.0f : 0.0f);
    }

    if (selected_i >= 0) {
        const auto& sr = nav_items_[static_cast<size_t>(selected_i)].rect;
        brush_->SetColor(pal.nav_selected);
        rt_->FillRectangle(sr, brush_);
        brush_->SetColor(HexColor(0xFFFFFF));
        rt_->FillRectangle(D2D1::RectF(dx, sr.top, dx + 4.0f, sr.bottom), brush_);
    }

    for (size_t i = 0; i < nav_items_.size(); ++i) {
        const auto& item = nav_items_[i];
        if (static_cast<int>(i) == hover_nav_idx_ && static_cast<int>(i) != selected_i && !item.is_account) {
            brush_->SetColor(pal.nav_hover);
            rt_->FillRectangle(item.rect, brush_);
        }
        float pad_x = item.is_account ? 18.0f : (item.indent > 0 ? 30.0f : 18.0f);
        brush_->SetColor(item.is_account ? pal.nav_text_muted : pal.nav_text);
        rt_->DrawTextW(item.label.c_str(), static_cast<UINT32>(item.label.size()),
            item.is_account ? tf_nav_small_ : tf_nav_,
            D2D1::RectF(dx + pad_x, item.rect.top + 8.0f, dx + dw - 12.0f, item.rect.bottom), brush_);
    }
    nav_scroll_.Clamp(std::max(0.0f, (y + nav_scroll_.pos) - list_top - (list_bot - list_top)));
    rt_->PopAxisAlignedClip();

    // Drawer footer: Settings
    brush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
    rt_->FillRectangle(D2D1::RectF(dx + 16.0f, H - 54.0f, dx + dw - 16.0f, H - 53.0f), brush_);
    nav_settings_rect_ = D2D1::RectF(dx, H - 50.0f, dx + dw, H - 4.0f);
    if (PtIn(nav_settings_rect_, mouse_x_, mouse_y_)) {
        brush_->SetColor(pal.nav_hover);
        rt_->FillRectangle(nav_settings_rect_, brush_);
    }
    brush_->SetColor(pal.nav_text);
    rt_->DrawTextW(L"Settings", 8, tf_nav_, D2D1::RectF(dx + 18.0f, nav_settings_rect_.top + 10.0f, dx + dw - 12.0f, nav_settings_rect_.bottom), brush_);

    rt_->PopAxisAlignedClip();
}

bool MetroApp::HandlePhoneMouseMove(float x, float y) {
    int new_cap = -1;
    if (PtIn(cap_min_rect_, x, y)) new_cap = 0;
    else if (PtIn(cap_max_rect_, x, y)) new_cap = 1;
    else if (PtIn(cap_close_rect_, x, y)) new_cap = 2;

    int new_pbtn = 0;
    if (!flyout_open_ && !phone_drawer_open_) {
        for (const auto& b : phone_appbar_buttons_) {
            if (PtIn(b.rect, x, y)) { new_pbtn = b.id; break; }
        }
        if (new_pbtn == 0 && phone_appbar_expanded_) {
            for (const auto& m : phone_menu_items_) {
                if (PtIn(m.rect, x, y)) { new_pbtn = m.id; break; }
            }
        }
    }

    int new_nav = -1;
    if (phone_drawer_open_) {
        for (size_t i = 0; i < nav_items_.size(); ++i) {
            if (PtIn(nav_items_[i].rect, x, y)) { new_nav = static_cast<int>(i); break; }
        }
    }

    int new_msg = -1;
    float items_top = kTopChromeH + (phone_search_open_ ? 130.0f : 88.0f);
    float content_bot = client_h_ - kPhoneAppBarH;
    if (!flyout_open_ && !phone_drawer_open_ && !phone_appbar_expanded_
        && phone_view_ == PhoneView::List && y >= items_top && y < content_bot) {
        int idx = static_cast<int>((y - items_top + list_scroll_.pos) / kMsgRowH);
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) new_msg = idx;
    }

    bool changed = (hover_cap_btn_ != new_cap) || (hover_phone_btn_id_ != new_pbtn)
                || (hover_nav_idx_ != new_nav) || (hover_msg_idx_ != new_msg)
                || flyout_open_ || phone_drawer_open_ || inline_reply_open_
                || PtIn(phone_back_rect_, x, y) || PtIn(phone_folder_hdr_rect_, x, y)
                || PtIn(phone_ellipsis_rect_, x, y)
                || PtIn(filter_rects_[0], x, y) || PtIn(filter_rects_[1], x, y) || PtIn(filter_rects_[2], x, y);

    hover_cap_btn_ = new_cap;
    hover_phone_btn_id_ = new_pbtn;
    hover_nav_idx_ = new_nav;
    hover_msg_idx_ = new_msg;
    if (changed && !anim_timer_on_) InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

bool MetroApp::HandlePhoneLButtonDown(float, float) {
    if (hover_msg_idx_ >= 0) {
        pressed_kind_ = 2;
        pressed_idx_ = hover_msg_idx_;
        press_scale_anim_.AnimateTo(0.975f, 0.08f);
        EnsureAnimTimer();
    }
    return true;
}

bool MetroApp::HandlePhoneLButtonUp(float x, float y) {
    // 1. Folders Drawer interactions
    if (phone_drawer_open_) {
        float dw = std::min(280.0f, client_w_ - 52.0f);
        if (x > dw) {
            SetPhoneDrawerOpen(false);
            return true;
        }
        if (PtIn(nav_settings_rect_, x, y)) {
            SetPhoneDrawerOpen(false);
            SetFlyoutOpen(true);
            return true;
        }
        for (const auto& item : nav_items_) {
            if (PtIn(item.rect, x, y) && !item.is_account) {
                active_nav_ = item;
                list_scroll_.JumpTo(0.0f);
                RefreshMessageList();
                SetPhoneDrawerOpen(false);
                if (phone_view_ != PhoneView::List) SetPhoneView(PhoneView::List, false);
                list_enter_anim_.Restart(0.0f, 1.0f, 0.36f);
                EnsureAnimTimer();
                return true;
            }
        }
        return true;
    }

    // 2. Top-left Back arrow
    if (phone_view_ != PhoneView::List && PtIn(phone_back_rect_, x, y)) {
        if (phone_view_ == PhoneView::Compose) {
            OpenCompose(false);
        } else {
            SetPhoneView(PhoneView::List, false);
        }
        return true;
    }

    // 3. Windows Phone Bottom AppBar & Ellipsis & Menu
    if (PtIn(phone_ellipsis_rect_, x, y)) {
        SetPhoneAppBarExpanded(!phone_appbar_expanded_);
        return true;
    }
    float cur_bar_h = phone_appbar_expanded_ ? kPhoneAppBarOpenH : kPhoneAppBarH;
    if (y >= client_h_ - cur_bar_h) {
        for (const auto& b : phone_appbar_buttons_) {
            if (b.enabled && PtIn(b.rect, x, y)) {
                SetPhoneAppBarExpanded(false);
                switch (b.id) {
                    case kWpActNew:     OpenCompose(true); break;
                    case kWpActSync:    SyncCurrentViewAsync(); break;
                    case kWpActSearch:
                        phone_search_open_ = !phone_search_open_;
                        LayoutNativeControls();
                        if (phone_search_open_ && edit_search_) SetFocus(edit_search_);
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        break;
                    case kWpActFolders: SetPhoneDrawerOpen(true); break;
                    case kWpActBack:    SetPhoneView(PhoneView::List, false); break;
                    case kWpActReply:   OpenInlineReply(!inline_reply_open_); break;
                    case kWpActRead:    if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); break;
                    case kWpActStar:    if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); break;
                    case kWpActSend:
                        if (!sending_ && !accounts_.empty()) {
                            const auto& from = accounts_[static_cast<size_t>(compose_from_idx_ % static_cast<int>(accounts_.size()))];
                            SendMailAsync(from.account_id, GetEditUtf8(edit_compose_to_), GetEditUtf8(edit_compose_subj_),
                                          GetEditUtf8(edit_compose_body_), "", false, compose_markdown_);
                        }
                        break;
                    case kWpActDiscard: OpenCompose(false); break;
                    case kWpActFormat:
                        compose_markdown_ = !compose_markdown_;
                        if (compose_preview_) UpdateComposePreview();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        break;
                    case kWpActPreview:
                        compose_preview_ = !compose_preview_;
                        reading_scroll_.JumpTo(0.0f);
                        LayoutNativeControls();
                        if (compose_preview_) UpdateComposePreview();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        break;
                }
                return true;
            }
        }
        if (phone_appbar_expanded_) {
            for (const auto& m : phone_menu_items_) {
                if (PtIn(m.rect, x, y)) {
                    SetPhoneAppBarExpanded(false);
                    switch (m.id) {
                        case kWpMenuTheme:
                            dark_mode_ = !dark_mode_;
                            dark_switch_anim_.AnimateTo(dark_mode_ ? 1.0f : 0.0f, 0.22f);
                            UpdateEditBrush();
                            SaveSettingsToRegistry();
                            EnsureAnimTimer();
                            break;
                        case kWpMenuSettings: SetFlyoutOpen(true); break;
                        case kWpMenuDesktop:  TogglePhoneWindowSize(); break;
                    }
                    return true;
                }
            }
        }
        return true;
    } else if (phone_appbar_expanded_) {
        SetPhoneAppBarExpanded(false);
        return true;
    }

    // 4. List View interactions: Folder Eyebrow, WP8.1 Pivot Tabs, Message Tap
    if (phone_view_ == PhoneView::List) {
        if (PtIn(phone_folder_hdr_rect_, x, y)) {
            SetPhoneDrawerOpen(true);
            return true;
        }
        for (int i = 0; i < 3; ++i) {
            if (PtIn(filter_rects_[i], x, y)) {
                int old_i = static_cast<int>(filter_);
                filter_ = static_cast<FilterKind>(i);
                phone_pivot_dir_ = (i >= old_i) ? 1.0f : -1.0f;
                list_scroll_.JumpTo(0.0f);
                RefreshMessageList();
                phone_pivot_anim_.Restart(0.0f, 1.0f, 0.30f);
                list_enter_anim_.Restart(0.0f, 1.0f, 0.30f);
                EnsureAnimTimer();
                return true;
            }
        }
        float items_top = kTopChromeH + (phone_search_open_ ? 130.0f : 88.0f);
        if (y >= items_top && y < client_h_ - kPhoneAppBarH) {
            int idx = static_cast<int>((y - items_top + list_scroll_.pos) / kMsgRowH);
            if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
                OpenInlineReply(false);
                LoadAndShowMessage(messages_[static_cast<size_t>(idx)]);
                return true;
            }
        }
        return true;
    }

    // 5. Compose View: Attach, Attachment Chips, & From switcher
    if (phone_view_ == PhoneView::Compose) {
        if (PtIn(compose_attach_rect_, x, y)) {
            PickComposeAttachments();
            return true;
        }
        for (size_t i = 0; i < compose_att_rects_.size() && i < compose_attachments_.size(); ++i) {
            if (PtIn(compose_att_rects_[i], x, y)) {
                compose_attachments_.erase(compose_attachments_.begin() + static_cast<ptrdiff_t>(i));
                LayoutNativeControls();
                InvalidateRect(hwnd_, nullptr, FALSE);
                return true;
            }
        }
        if (!accounts_.empty() && PtIn(compose_from_rect_, x, y)) {
            compose_from_idx_ = (compose_from_idx_ + 1) % static_cast<int>(accounts_.size());
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return true;
    }

    // 6. Reading View: Attachment chips, Inline Reply & HTML links
    if (has_active_msg_) {
        for (const auto& pair : read_att_rects_) {
            if (PtIn(pair.second, x, y)) {
                DownloadAndSaveAttachment(pair.first);
                return true;
            }
        }
    }
    if (inline_reply_open_) {
        if (PtIn(inline_discard_rect_, x, y)) { OpenInlineReply(false); return true; }
        if (PtIn(inline_send_rect_, x, y) && !sending_ && has_active_msg_) {
            std::string subj = active_msg_.subject;
            if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
            SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                          GetEditUtf8(edit_inline_reply_), active_msg_.message_id, true, true);
            return true;
        }
    }
    if (has_active_msg_ && PtIn(html_area_rect_, x, y)) {
        float lx = x - (html_area_rect_.left + 12.0f);
        float ly = y - (html_area_rect_.top + 10.0f) + reading_scroll_.pos;
        std::string url = html_canvas_.HitTestLink(lx, ly);
        if (!url.empty()) {
            std::wstring wurl = Utf8ToW(url.c_str());
            ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowToast(L"Opened Link", wurl);
        }
    }
    return true;
}

void MetroApp::OnMouseMove(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;

    if (html_selecting_) {
        if (!html_dragged_ && (std::fabs(x - html_sel_down_x_) > 3.0f || std::fabs(y - html_sel_down_y_) > 3.0f)) {
            html_dragged_ = true;
        }
        if (html_dragged_) {
            float pad_x = IsPhoneMode() ? 12.0f : 16.0f;
            float pad_y = IsPhoneMode() ? 10.0f : 14.0f;
            float lx = x - (html_area_rect_.left + pad_x);
            float ly = y - (html_area_rect_.top + pad_y) + reading_scroll_.pos;
            html_canvas_.SelectRange(html_sel_anchor_x_, html_sel_anchor_y_, lx, ly);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }

    if (IsPhoneMode()) {
        HandlePhoneMouseMove(x, y);
        return;
    }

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
                || flyout_open_ || compose_open_ || inline_reply_open_ || !active_attachments_.empty()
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

    if (!flyout_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()
        && (!IsPhoneMode() || (phone_view_ == PhoneView::Reading && !phone_drawer_open_ && !phone_appbar_expanded_))
        && PtIn(html_area_rect_, x, y)) {
        float pad_x = IsPhoneMode() ? 12.0f : 16.0f;
        float pad_y = IsPhoneMode() ? 10.0f : 14.0f;
        html_selecting_ = true;
        html_dragged_ = false;
        html_sel_down_x_ = x;
        html_sel_down_y_ = y;
        html_sel_anchor_x_ = x - (html_area_rect_.left + pad_x);
        html_sel_anchor_y_ = y - (html_area_rect_.top + pad_y) + reading_scroll_.pos;
        if (html_canvas_.HasSelection()) {
            html_canvas_.ClearSelection();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        SetCapture(hwnd_);
        return;
    }

    if (IsPhoneMode()) {
        HandlePhoneLButtonDown(x, y);
        return;
    }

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
    if (html_selecting_) {
        bool was_dragged = html_dragged_;
        html_selecting_ = false;
        html_dragged_ = false;
        ReleaseCapture();
        if (!was_dragged && has_active_msg_ && PtIn(html_area_rect_, x, y)) {
            float pad_x = IsPhoneMode() ? 12.0f : 16.0f;
            float pad_y = IsPhoneMode() ? 10.0f : 14.0f;
            float lx = x - (html_area_rect_.left + pad_x);
            float ly = y - (html_area_rect_.top + pad_y) + reading_scroll_.pos;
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
        float fw = std::min(client_w_, kFlyoutW);
        if (x < client_w_ - fw) {
            SetFlyoutOpen(false);
            return;
        }
        if (PtIn(flyout_phone_rect_, x, y)) {
            SetFlyoutOpen(false);
            TogglePhoneWindowSize();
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
                bool should_exit = false;
                if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Metro, &should_exit)) {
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
        if (PtIn(flyout_refresh_rect_, x, y)) {
            int next_mins = BurnMail::UiCommon::NextAutoRefreshPreset(auto_refresh_minutes_);
            ConfigureAutoRefreshTimer(next_mins, true);
            ShowToast(L"Auto-Refresh Inbox", L"Interval: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(next_mins));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (PtIn(flyout_ms_oauth_rect_, x, y)) {
            StartOutlookOAuthFlow(flyout_add_mode_ ? flyout_direct_proxy_ : current_direct_proxy_,
                                  flyout_add_mode_ ? GetEditUtf8(edit_acc_email_) : std::string());
            return;
        }
        if (PtIn(flyout_qr_rect_, x, y)) {
            auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(
                accounts_, auto_refresh_minutes_, dark_mode_ ? "Dark" : "Light");
            BurnMail::WinUi::ShowConfigExportQrDialog(hwnd_, payload);
            return;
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
                        case kAppBarPhone:
                            TogglePhoneWindowSize();
                            break;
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
    if (IsPhoneMode()) {
        HandlePhoneLButtonUp(x, y);
        return;
    }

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
                if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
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
    if (!flyout_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()
        && (!IsPhoneMode() || phone_view_ == PhoneView::Reading)
        && PtIn(html_area_rect_, x, y)) {
        float pad_x = IsPhoneMode() ? 12.0f : 16.0f;
        float pad_y = IsPhoneMode() ? 10.0f : 14.0f;
        float lx = x - (html_area_rect_.left + pad_x);
        float ly = y - (html_area_rect_.top + pad_y) + reading_scroll_.pos;
        html_canvas_.SelectWord(lx, ly);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (IsPhoneMode()) return;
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

void MetroApp::OnRButtonUp(float rx, float ry) {
    if (!flyout_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()
        && (!IsPhoneMode() || phone_view_ == PhoneView::Reading)
        && PtIn(html_area_rect_, rx, ry)) {
        HMENU menu = CreatePopupMenu();
        if (menu) {
            AppendMenuW(menu, html_canvas_.HasSelection() ? MF_STRING : (MF_STRING | MF_GRAYED), 1, L"Copy\tCtrl+C");
            AppendMenuW(menu, MF_STRING, 2, L"Select All\tCtrl+A");
            POINT spt{ static_cast<LONG>(std::round(rx * dpi_scale_)), static_cast<LONG>(std::round(ry * dpi_scale_)) };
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
        return;
    }
    if (flyout_open_) {
        SetFlyoutOpen(false);
    } else if (IsPhoneMode()) {
        if (phone_drawer_open_) SetPhoneDrawerOpen(false);
        else SetPhoneAppBarExpanded(!phone_appbar_expanded_);
    } else {
        ToggleAppBar();
    }
}

void MetroApp::OnMouseWheel(float x, float, int delta) {
    float step = -static_cast<float>(delta) * 0.75f;
    if (IsPhoneMode()) {
        if (phone_drawer_open_) nav_scroll_.AddDelta(step);
        else if (phone_view_ == PhoneView::List) list_scroll_.AddDelta(step);
        else reading_scroll_.AddDelta(step);
        EnsureAnimTimer();
        return;
    }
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
        else if (IsPhoneMode() && phone_drawer_open_) SetPhoneDrawerOpen(false);
        else if (IsPhoneMode() && phone_appbar_expanded_) SetPhoneAppBarExpanded(false);
        else if (IsPhoneMode() && phone_search_open_) { phone_search_open_ = false; LayoutNativeControls(); InvalidateRect(hwnd_, nullptr, FALSE); }
        else if (appbar_open_) SetAppBarOpen(false);
        else if (inline_reply_open_) OpenInlineReply(false);
        else if (compose_open_) OpenCompose(false);
        else if (IsPhoneMode() && phone_view_ != PhoneView::List) SetPhoneView(PhoneView::List, false);
        return;
    }
    if (alt && vk == 'A') {
        if (IsPhoneMode()) SetPhoneAppBarExpanded(!phone_appbar_expanded_);
        else ToggleAppBar();
        return;
    }
    if (vk == VK_F5) { SyncCurrentViewAsync(); return; }
    if (ctrl && vk == 'C' && GetFocus() == hwnd_ && !flyout_open_ && !compose_open_ && html_canvas_.HasSelection()) {
        if (BurnMail::WinCommon::CopyUtf8ToClipboard(hwnd_, html_canvas_.SelectedText())) {
            ShowToast(L"Copied", L"Selected text copied to clipboard");
        }
        return;
    }
    if (ctrl && vk == 'A' && GetFocus() == hwnd_ && !flyout_open_ && !compose_open_ && has_active_msg_ && html_canvas_.HasDocument()) {
        html_canvas_.SelectAll();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (ctrl && vk == 'N') { OpenCompose(true); return; }
    if (ctrl && vk == 'F') {
        if (IsPhoneMode()) {
            if (phone_view_ != PhoneView::List) SetPhoneView(PhoneView::List, false);
            phone_search_open_ = true;
            LayoutNativeControls();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        if (edit_search_) SetFocus(edit_search_);
        return;
    }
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

void BURNMAIL_CALL MetroApp::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data) {
    BurnMail::UiCommon::PersistRefreshedTokensToVault<SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<MetroApp*>(user_data);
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

void MetroApp::ConfigureAutoRefreshTimer(int minutes, bool persist) {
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

void MetroApp::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email) {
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

            flyout_add_mode_ = false;
            LayoutNativeControls();
            RebuildNavItems();
            RefreshAccountFoldersAsync(res.account.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(L"Outlook Connected", Utf8ToW(res.account.email.c_str()));
        });
    }).detach();
}

void MetroApp::SyncIdleWatchers() {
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

bool MetroApp::EnsureClientOpen(bool direct_proxy) {
    if (client_ && current_direct_proxy_ == direct_proxy) return true;
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    std::string db_path = BurnMail::WinCommon::ResolveAppDataDbPath("burnmail_metro.db");
    opts.db_path = db_path.c_str();
    opts.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &MetroApp::OnTokenRefreshedStatic;
    opts.user_data = this;
    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Failed to initialize core"));
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    html_canvas_.SetDirectProxy(direct_proxy);
    preview_canvas_.SetDirectProxy(direct_proxy);
    return true;
}

bool MetroApp::RegisterAccountInCore(const SavedAccount& acc) {
    if (!client_) return false;
    bm_error_t* err = nullptr;
    if (BurnMail::UiCommon::UpsertAccountToClient(client_, acc, &err) != BM_OK) {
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
    local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
    std::wstring dlbl = local_drafts_.empty()
        ? L"Local Drafts"
        : (L"Local Drafts (" + std::to_wstring(local_drafts_.size()) + L")");
    if (accounts_.empty()) {
        SyncIdleWatchers();
        nav_items_.push_back({ false, false, "", "__LOCAL_DRAFTS__", "Local Drafts", dlbl, 0, {} });
        return;
    }
    SyncIdleWatchers();

    nav_items_.push_back({ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", 0, {} });
    nav_items_.push_back({ false, false, "", "__LOCAL_DRAFTS__", "Local Drafts", dlbl, 0, {} });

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
    html_canvas_.ClearInlineAssets();
    active_attachments_ = BurnMail::UiCommon::ExtractVisibleAttachments(detail);
    read_att_rects_.clear();
    std::vector<std::pair<std::string, std::string>> inline_parts;
    for (size_t i = 0; i < detail->attachment_count; ++i) {
        const auto& att = detail->attachments[i];
        if (att.part_id && att.part_id[0] && att.content_id && att.content_id[0]) {
            inline_parts.emplace_back(att.part_id, att.content_id);
        }
    }
    bm_message_detail_free(detail);
    LayoutNativeControls();

    uint64_t seq = msg_load_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (!inline_parts.empty()) {
        auto alive = alive_;
        bm_client_t* cli = client_;
        std::thread([this, alive, cli, msg, seq, inline_parts = std::move(inline_parts)]() {
            auto assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, msg.account_id, msg.folder_id, msg.uid, inline_parts);
            if (!assets.empty() && alive->load(std::memory_order_acquire)) {
                PostUiTask([this, alive, seq, assets = std::move(assets)]() mutable {
                    if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                    html_canvas_.SetInlineAssets(std::move(assets));
                    float rw = IsPhoneMode()
                        ? std::max(240.0f, client_w_ - 56.0f)
                        : std::max(260.0f, client_w_ - nav_width_ - list_width_ - 72.0f);
                    html_canvas_.Layout(rw, true);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                });
            }
        }).detach();
    }

    reading_scroll_.JumpTo(0.0f);
    float rw = IsPhoneMode()
        ? std::max(240.0f, client_w_ - 56.0f)
        : std::max(260.0f, client_w_ - nav_width_ - list_width_ - 96.0f);
    RenderActiveBody(rw);

    if (IsPhoneMode()) {
        SetPhoneView(PhoneView::Reading, true);
    } else {
        reading_enter_anim_.Restart(0.0f, 1.0f, 0.36f);
        EnsureAnimTimer();
    }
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
        active_draft_id_.clear();
        OpenInlineReply(false);
        SetEditUtf8(edit_compose_to_, "");
        SetEditUtf8(edit_compose_subj_, "");
        SetEditUtf8(edit_compose_body_, "");
        compose_attachments_.clear();
        if (IsPhoneMode()) {
            SetPhoneView(PhoneView::Compose, true);
        } else {
            reading_enter_anim_.Restart(0.0f, 1.0f, 0.34f);
            EnsureAnimTimer();
        }
    } else if (IsPhoneMode()) {
        SetPhoneView(has_active_msg_ ? PhoneView::Reading : PhoneView::List, false);
    }
    LayoutNativeControls();
    if (open && edit_compose_to_) SetFocus(edit_compose_to_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MetroApp::SaveCurrentDraft() {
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

void MetroApp::OpenLocalDraftInCompose(const std::string& draft_id) {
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
    if (IsPhoneMode()) {
        SetPhoneView(PhoneView::Compose, true);
    } else {
        reading_enter_anim_.Restart(0.0f, 1.0f, 0.34f);
        EnsureAnimTimer();
    }
    LayoutNativeControls();
    if (edit_compose_body_) SetFocus(edit_compose_body_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MetroApp::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att) {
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

void MetroApp::PickComposeAttachments() {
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
    float rw = IsPhoneMode()
        ? std::max(240.0f, client_w_ - 56.0f)
        : std::max(260.0f, client_w_ - nav_width_ - list_width_ - 96.0f);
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
                    all_atts.push_back(att);
                }
            }
            bm_error_free(merr);
        }
        for (const auto& ua : user_atts) {
            bm_attachment_input_t att{};
            att.filename  = ua.filename.c_str();
            att.mime_type = ua.mime_type.c_str();
            att.data      = ua.bytes.empty() ? nullptr : ua.bytes.data();
            att.data_len  = ua.bytes.size();
            att.content_id = nullptr;
            att.is_inline  = false;
            all_atts.push_back(att);
        }

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        draft.subject = subject.c_str();
        draft.body_plain = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) draft.body_html = compiled->html;
        if (!all_atts.empty()) {
            draft.attachments = all_atts.data();
            draft.attachment_count = all_atts.size();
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
