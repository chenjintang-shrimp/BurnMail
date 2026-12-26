#pragma once

#include <windows.h>
#include <cstring>
#include <string>

namespace BurnMail::WinCommon {

inline bool CopyUtf8ToClipboard(HWND owner, const std::string& utf8) {
    if (utf8.empty()) return false;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) return false;

    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();

    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(wlen + 1) * sizeof(wchar_t));
    if (!hmem) {
        CloseClipboard();
        return false;
    }

    auto* dst = static_cast<wchar_t*>(GlobalLock(hmem));
    if (!dst) {
        GlobalFree(hmem);
        CloseClipboard();
        return false;
    }

    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), dst, wlen);
    dst[wlen] = L'\0';
    GlobalUnlock(hmem);

    if (!SetClipboardData(CF_UNICODETEXT, hmem)) {
        GlobalFree(hmem);
        CloseClipboard();
        return false;
    }

    CloseClipboard();
    return true;
}

} // namespace BurnMail::WinCommon
