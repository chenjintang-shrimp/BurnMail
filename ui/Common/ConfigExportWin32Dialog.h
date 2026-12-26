#pragma once

#ifdef _WIN32

#include <burnmail/burnmail.h>
#include "BurnMailUriHelper.h"
#include "QrCodeHelper.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>
#include <vector>

namespace BurnMail::WinUi {

namespace detail {

inline std::wstring Utf8ToWideSimple(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

inline void CopyTextToClipboard(HWND owner, const std::string& utf8) {
    std::wstring w = Utf8ToWideSimple(utf8);
    if (w.empty()) return;
    if (!OpenClipboard(owner)) return;
    EmptyClipboard();
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hg) {
        void* p = GlobalLock(hg);
        if (p) {
            std::memcpy(p, w.c_str(), bytes);
            GlobalUnlock(hg);
            SetClipboardData(CF_UNICODETEXT, hg);
        } else {
            GlobalFree(hg);
        }
    }
    CloseClipboard();
}

inline std::string RandomPin6() {
    unsigned int seed = static_cast<unsigned int>(GetTickCount()) ^ static_cast<unsigned int>(std::time(nullptr));
    std::srand(seed);
    int v = 100000 + (std::rand() % 900000);
    return std::to_string(v);
}

enum ControlIds : int {
    kIdModeLan    = 4001,
    kIdModeOff    = 4002,
    kIdChkCreds   = 4003,
    kIdChkPin     = 4004,
    kIdBtnPrev    = 4005,
    kIdBtnNext    = 4006,
    kIdBtnRegen   = 4007,
    kIdBtnCopy    = 4008,
    kIdBtnClose   = 4009,
    kIdTimerPoll  = 4010
};

inline UINT GetWindowDpiCompat(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static GetDpiForWindowFn fn = []() -> GetDpiForWindowFn {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        return u32 ? reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(u32, "GetDpiForWindow")) : nullptr;
    }();
    if (fn && hwnd) {
        UINT d = fn(hwnd);
        if (d >= 96) return d;
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = hdc ? static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX)) : 96u;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi >= 96 ? dpi : 96u;
}

inline void AdjustWindowRectForDpiCompat(RECT* rc, DWORD style, DWORD ex_style, UINT dpi) {
    using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static AdjustForDpiFn fn = []() -> AdjustForDpiFn {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        return u32 ? reinterpret_cast<AdjustForDpiFn>(GetProcAddress(u32, "AdjustWindowRectExForDpi")) : nullptr;
    }();
    if (fn) {
        fn(rc, style, FALSE, ex_style, dpi);
    } else {
        AdjustWindowRectEx(rc, style, FALSE, ex_style);
    }
}

struct QrDialogState {
    BurnMail::Uri::ConfigPayload payload;
    bool lan_mode          = true;
    bool include_creds     = false;
    bool use_pin           = true;
    std::string pin_code;

    bm_transfer_lan_t* lan_handle = nullptr;
    std::string        lan_uri;
    int                lan_state  = BM_TRANSFER_LAN_WAITING;
    uint32_t           lan_rem    = 120;

    std::vector<std::string> offline_frames;
    size_t                   frame_idx = 0;

    BurnMail::Qr::QrMatrix   qr_matrix;
    std::wstring             status_text;
    std::wstring             sub_text;
    HFONT                    font_ui   = nullptr;
    HFONT                    font_bold = nullptr;
    HBRUSH                   bg_brush  = nullptr;
    UINT                     dpi       = 96;
    bool                     done      = false;

    HWND h_lan   = nullptr;
    HWND h_off   = nullptr;
    HWND h_creds = nullptr;
    HWND h_pin   = nullptr;
    HWND h_prev  = nullptr;
    HWND h_next  = nullptr;
    HWND h_regen = nullptr;
    HWND h_copy  = nullptr;
    HWND h_close = nullptr;

    int S(int dip) const {
        return MulDiv(dip, static_cast<int>(dpi), 96);
    }

    void StopLan() {
        if (lan_handle) {
            bm_transfer_lan_stop(lan_handle);
            lan_handle = nullptr;
        }
        lan_uri.clear();
    }

    void RebuildSession(HWND hwnd) {
        StopLan();
        offline_frames.clear();
        frame_idx = 0;
        qr_matrix = {};

        std::string json = BurnMail::Uri::EncodePayloadJson(payload, include_creds);

        if (lan_mode) {
            char* uri_c = nullptr;
            bm_error_t* err = nullptr;
            bm_status_t st = bm_transfer_lan_start(json.c_str(), json.size(), 120, &lan_handle, &uri_c, &err);
            if (st == BM_OK && lan_handle && uri_c) {
                lan_uri = uri_c;
                bm_string_free(uri_c);
                lan_state = BM_TRANSFER_LAN_WAITING;
                lan_rem   = 120;
                qr_matrix = BurnMail::Qr::Encode(lan_uri, BurnMail::Qr::EccLevel::Low);
                status_text = L"LAN AES-256-GCM One-Time Pairing  (" + std::to_wstring(lan_rem) + L"s left)";
                sub_text = L"Scan with phone camera -> burnmail://pair (zero secrets in QR; burns after 1 scan)";
            } else {
                std::string em = (err && err->message) ? err->message : "Failed to start LAN pairing";
                bm_error_free(err);
                lan_state = BM_TRANSFER_LAN_STOPPED;
                status_text = L"LAN Error: " + Utf8ToWideSimple(em);
                sub_text = L"Switch to Offline QR mode below.";
            }
        } else {
            if (pin_code.empty()) pin_code = RandomPin6();
            char* frames_c = nullptr;
            bm_error_t* err = nullptr;
            bm_status_t st = bm_transfer_offline_encode(
                json.c_str(), json.size(),
                use_pin ? pin_code.c_str() : nullptr,
                420, &frames_c, &err);
            if (st == BM_OK && frames_c) {
                std::istringstream iss(frames_c);
                std::string line;
                while (std::getline(iss, line)) {
                    if (!line.empty()) offline_frames.push_back(line);
                }
                bm_string_free(frames_c);
                UpdateOfflineQr();
            } else {
                std::string em = (err && err->message) ? err->message : "Offline encode failed";
                bm_error_free(err);
                status_text = L"Offline QR Error: " + Utf8ToWideSimple(em);
                sub_text.clear();
            }
        }

        UpdateControlsVisibility();
        InvalidateRect(hwnd, nullptr, TRUE);
    }

    void UpdateOfflineQr() {
        if (offline_frames.empty()) {
            qr_matrix = {};
            return;
        }
        if (frame_idx >= offline_frames.size()) frame_idx = 0;
        qr_matrix = BurnMail::Qr::Encode(offline_frames[frame_idx], BurnMail::Qr::EccLevel::Low);
        std::wstring ftag = L"Offline QR  |  Frame " + std::to_wstring(frame_idx + 1) +
                            L" / " + std::to_wstring(offline_frames.size());
        if (qr_matrix.Valid()) {
            ftag += L"  (V" + std::to_wstring(qr_matrix.version) + L")";
        }
        status_text = ftag;
        if (use_pin) {
            sub_text = L"PBKDF2 + AES-256-GCM Encrypted   |   Transfer PIN:  " + Utf8ToWideSimple(pin_code);
        } else {
            sub_text = L"Unencrypted offline QR (SHA-256 checksummed; short-lived access tokens stripped)";
        }
    }

    void UpdateControlsVisibility() {
        if (h_lan)  SendMessageW(h_lan,  BM_SETCHECK, lan_mode ? BST_CHECKED : BST_UNCHECKED, 0);
        if (h_off)  SendMessageW(h_off,  BM_SETCHECK, !lan_mode ? BST_CHECKED : BST_UNCHECKED, 0);
        if (h_creds) SendMessageW(h_creds, BM_SETCHECK, include_creds ? BST_CHECKED : BST_UNCHECKED, 0);
        if (h_pin) {
            SendMessageW(h_pin, BM_SETCHECK, use_pin ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(h_pin, !lan_mode);
        }
        bool multi = !lan_mode && offline_frames.size() > 1;
        if (h_prev) EnableWindow(h_prev, multi);
        if (h_next) EnableWindow(h_next, multi);
    }

    std::string CopyableText() const {
        if (lan_mode) return lan_uri;
        std::string out;
        for (size_t i = 0; i < offline_frames.size(); ++i) {
            if (i > 0) out += "\n";
            out += offline_frames[i];
        }
        return out;
    }
};

inline LRESULT CALLBACK QrDialogWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<QrDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<QrDialogState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->dpi = GetWindowDpiCompat(hwnd);

            st->bg_brush = CreateSolidBrush(RGB(246, 248, 252));
            st->font_ui = CreateFontW(-st->S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            st->font_bold = CreateFontW(-st->S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            auto mk = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
                HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                    st->S(x), st->S(y), st->S(w), st->S(h),
                    hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), cs->hInstance, nullptr);
                SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st->font_ui), TRUE);
                return c;
            };

            // Client layout in 96-DPI DIPs: 560 x 524
            st->h_lan   = mk(L"BUTTON", L"LAN Encrypted (Recommended)", BS_AUTORADIOBUTTON | WS_GROUP, 24, 16, 256, 24, kIdModeLan);
            st->h_off   = mk(L"BUTTON", L"Offline QR (PIN + Multi-Part)", BS_AUTORADIOBUTTON, 288, 16, 256, 24, kIdModeOff);
            st->h_creds = mk(L"BUTTON", L"Include passwords && OAuth refresh tokens (access tokens stripped)",
                             BS_AUTOCHECKBOX, 24, 412, 512, 24, kIdChkCreds);
            st->h_pin   = mk(L"BUTTON", L"Encrypt Offline QR with 6-digit PIN (PBKDF2 + AES-256-GCM)",
                             BS_AUTOCHECKBOX, 24, 440, 512, 24, kIdChkPin);

            st->h_prev  = mk(L"BUTTON", L"< Prev", BS_PUSHBUTTON, 24, 476, 82, 32, kIdBtnPrev);
            st->h_next  = mk(L"BUTTON", L"Next >", BS_PUSHBUTTON, 114, 476, 82, 32, kIdBtnNext);
            st->h_regen = mk(L"BUTTON", L"Regenerate", BS_PUSHBUTTON, 224, 476, 104, 32, kIdBtnRegen);
            st->h_copy  = mk(L"BUTTON", L"Copy Link", BS_PUSHBUTTON, 336, 476, 100, 32, kIdBtnCopy);
            st->h_close = mk(L"BUTTON", L"Close", BS_DEFPUSHBUTTON, 444, 476, 92, 32, kIdBtnClose);

            SetTimer(hwnd, kIdTimerPoll, 500, nullptr);
            st->RebuildSession(hwnd);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            if (st && st->bg_brush) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetBkMode(hdc, TRANSPARENT);
                SetBkColor(hdc, RGB(246, 248, 252));
                return reinterpret_cast<LRESULT>(st->bg_brush);
            }
            break;
        }
        case WM_TIMER: {
            if (st && wp == kIdTimerPoll && st->lan_mode && st->lan_handle) {
                uint32_t rem = 0;
                int s = static_cast<int>(bm_transfer_lan_status(st->lan_handle, &rem));
                bool changed = (s != st->lan_state || rem != st->lan_rem);
                st->lan_state = s;
                st->lan_rem   = rem;
                if (s == BM_TRANSFER_LAN_WAITING) {
                    st->status_text = L"LAN AES-256-GCM One-Time Pairing  (" + std::to_wstring(rem) + L"s left)";
                } else if (s == BM_TRANSFER_LAN_DELIVERED) {
                    st->qr_matrix = {};
                    st->status_text = L"Delivered & Burned!";
                    st->sub_text = L"Config received once over LAN; temporary AES-256-GCM key wiped.";
                    st->StopLan();
                    changed = true;
                } else if (s == BM_TRANSFER_LAN_EXPIRED) {
                    st->qr_matrix = {};
                    st->status_text = L"One-Time Pairing Expired";
                    st->sub_text = L"Click 'Regenerate' to start a fresh 120s encrypted pairing session.";
                    st->StopLan();
                    changed = true;
                }
                if (changed) InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wp);
            if (id == kIdModeLan && !st->lan_mode) {
                st->lan_mode = true;
                st->RebuildSession(hwnd);
            } else if (id == kIdModeOff && st->lan_mode) {
                st->lan_mode = false;
                st->RebuildSession(hwnd);
            } else if (id == kIdChkCreds) {
                st->include_creds = (SendMessageW(st->h_creds, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->RebuildSession(hwnd);
            } else if (id == kIdChkPin) {
                st->use_pin = (SendMessageW(st->h_pin, BM_GETCHECK, 0, 0) == BST_CHECKED);
                st->RebuildSession(hwnd);
            } else if (id == kIdBtnPrev && !st->offline_frames.empty()) {
                st->frame_idx = (st->frame_idx + st->offline_frames.size() - 1) % st->offline_frames.size();
                st->UpdateOfflineQr();
                InvalidateRect(hwnd, nullptr, TRUE);
            } else if (id == kIdBtnNext && !st->offline_frames.empty()) {
                st->frame_idx = (st->frame_idx + 1) % st->offline_frames.size();
                st->UpdateOfflineQr();
                InvalidateRect(hwnd, nullptr, TRUE);
            } else if (id == kIdBtnRegen) {
                if (!st->lan_mode) st->pin_code = RandomPin6();
                st->RebuildSession(hwnd);
            } else if (id == kIdBtnCopy) {
                std::string txt = st->CopyableText();
                if (!txt.empty()) {
                    CopyTextToClipboard(hwnd, txt);
                    st->sub_text = L"Copied burnmail:// link to clipboard!";
                    InvalidateRect(hwnd, nullptr, TRUE);
                }
            } else if (id == kIdBtnClose || id == IDCANCEL) {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            if (st && st->bg_brush) {
                FillRect(hdc, &rc, st->bg_brush);
            } else {
                HBRUSH bg = CreateSolidBrush(RGB(246, 248, 252));
                FillRect(hdc, &rc, bg);
                DeleteObject(bg);
            }

            const int card_sz = st ? st->S(284) : 284;
            const int card_left = ((rc.right - rc.left) - card_sz) / 2;
            const int card_top = st ? st->S(50) : 50;
            RECT card{ card_left, card_top, card_left + card_sz, card_top + card_sz };

            HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
            HPEN border = CreatePen(PS_SOLID, 1, RGB(212, 218, 226));
            HGDIOBJ old_b = SelectObject(hdc, white);
            HGDIOBJ old_p = SelectObject(hdc, border);
            const int rad = st ? st->S(14) : 14;
            RoundRect(hdc, card.left, card.top, card.right, card.bottom, rad, rad);
            SelectObject(hdc, old_b);
            SelectObject(hdc, old_p);
            DeleteObject(white);
            DeleteObject(border);

            if (st && st->qr_matrix.Valid()) {
                const int qz = 4;
                const int total = st->qr_matrix.size + qz * 2;
                const int pad = st->S(10);
                const int inner = card_sz - pad * 2;
                const double cell = static_cast<double>(inner) / static_cast<double>(total);
                const double ox = static_cast<double>(card.left + pad);
                const double oy = static_cast<double>(card.top + pad);

                HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
                for (int y = 0; y < st->qr_matrix.size; ++y) {
                    for (int x = 0; x < st->qr_matrix.size; ++x) {
                        if (st->qr_matrix.Get(x, y)) {
                            RECT cell_rc{
                                static_cast<LONG>(std::floor(ox + (x + qz) * cell)),
                                static_cast<LONG>(std::floor(oy + (y + qz) * cell)),
                                static_cast<LONG>(std::ceil(ox + (x + qz + 1) * cell)),
                                static_cast<LONG>(std::ceil(oy + (y + qz + 1) * cell))
                            };
                            FillRect(hdc, &cell_rc, black);
                        }
                    }
                }
                DeleteObject(black);
            } else if (st) {
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, st->lan_state == BM_TRANSFER_LAN_DELIVERED ? RGB(18, 122, 68) : RGB(110, 118, 130));
                SelectObject(hdc, st->font_bold);
                DrawTextW(hdc, st->status_text.c_str(), -1, &card, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            if (st) {
                SetBkMode(hdc, TRANSPARENT);
                SelectObject(hdc, st->font_bold);
                SetTextColor(hdc, st->lan_state == BM_TRANSFER_LAN_DELIVERED ? RGB(18, 122, 68) : RGB(24, 30, 40));
                RECT r1{ st->S(24), st->S(342), rc.right - st->S(24), st->S(366) };
                DrawTextW(hdc, st->status_text.c_str(), -1, &r1, DT_CENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

                SelectObject(hdc, st->font_ui);
                SetTextColor(hdc, RGB(88, 96, 110));
                RECT r2{ st->S(24), st->S(368), rc.right - st->S(24), st->S(406) };
                DrawTextW(hdc, st->sub_text.c_str(), -1, &r2, DT_CENTER | DT_WORDBREAK);
            }

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kIdTimerPoll);
            if (st) {
                st->StopLan();
                if (st->font_ui)   DeleteObject(st->font_ui);
                if (st->font_bold) DeleteObject(st->font_bold);
                if (st->bg_brush)  DeleteObject(st->bg_brush);
                st->done = true;
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace detail

/**
 * Displays a modal native Win32 Export Config QR dialog supporting both:
 *  1) One-Time LAN AES-256-GCM Encrypted Pairing (`burnmail://pair?v=2&...`)
 *  2) Offline PIN-Encrypted Multi-Part QR (`burnmail://import?v=2&...`)
 * Works across Aero (Win7), Metro (Win8), Fluent 1 (Win10), and Fluent 2 (Win11).
 */
inline void ShowConfigExportQrDialog(HWND parent, const BurnMail::Uri::ConfigPayload& payload) {
    static const wchar_t* kClassName = L"BurnMailExportQrDialogClass";
    HINSTANCE hinst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = detail::QrDialogWndProc;
    wc.hInstance     = hinst;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    detail::QrDialogState st;
    st.payload  = payload;
    st.pin_code = detail::RandomPin6();

    const UINT dpi = detail::GetWindowDpiCompat(parent);
    st.dpi = dpi;
    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP | WS_VISIBLE;
    const DWORD ex_style = WS_EX_DLGMODALFRAME;

    RECT wr{ 0, 0, MulDiv(560, static_cast<int>(dpi), 96), MulDiv(524, static_cast<int>(dpi), 96) };
    detail::AdjustWindowRectForDpiCompat(&wr, style, ex_style, dpi);
    const int dlg_w = wr.right - wr.left;
    const int dlg_h = wr.bottom - wr.top;

    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (parent && IsWindow(parent)) {
        RECT pr{};
        GetWindowRect(parent, &pr);
        x = pr.left + ((pr.right - pr.left) - dlg_w) / 2;
        y = pr.top  + ((pr.bottom - pr.top) - dlg_h) / 2;
    }

    HWND hwnd = CreateWindowExW(
        ex_style,
        kClassName,
        L"BurnMail — Export Config QR (burnmail://)",
        style,
        x, y, dlg_w, dlg_h,
        parent, nullptr, hinst, &st);
    if (!hwnd) return;

    if (parent) EnableWindow(parent, FALSE);

    MSG m{};
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            DestroyWindow(hwnd);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (parent) {
        EnableWindow(parent, TRUE);
        SetForegroundWindow(parent);
    }
}

} // namespace BurnMail::WinUi

#endif // _WIN32
