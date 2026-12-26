#pragma once

#include <windows.h>
#include <shlobj.h>

#include <filesystem>
#include <string>

namespace BurnMail::WinCommon {

inline std::string WideToUtf8Path(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWidePath(const char* s) {
    if (!s || !s[0]) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

inline std::string ResolveAppDataDbPath(const char* filename) {
    namespace fs = std::filesystem;
    std::wstring wname = Utf8ToWidePath(filename);
    if (wname.empty()) return filename ? filename : ":memory:";

    fs::path dir;
    wchar_t local_buf[MAX_PATH * 2]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local_buf, static_cast<DWORD>(std::size(local_buf)));
    if (n > 0 && n < std::size(local_buf)) {
        dir = fs::path(local_buf) / L"BurnMail";
    } else {
        wchar_t exe_buf[MAX_PATH * 4]{};
        DWORD en = GetModuleFileNameW(nullptr, exe_buf, static_cast<DWORD>(std::size(exe_buf)));
        if (en > 0) dir = fs::path(exe_buf).parent_path();
    }

    std::error_code ec;
    if (!dir.empty()) {
        fs::create_directories(dir, ec);
        fs::path target = dir / wname;
        if (!fs::exists(target, ec)) {
            // Migrate any legacy relative DB (exe dir or current working dir) transparently
            wchar_t exe_buf[MAX_PATH * 4]{};
            DWORD en = GetModuleFileNameW(nullptr, exe_buf, static_cast<DWORD>(std::size(exe_buf)));
            fs::path candidates[2] = {
                en > 0 ? (fs::path(exe_buf).parent_path() / wname) : fs::path{},
                fs::current_path(ec) / wname
            };
            for (const auto& legacy : candidates) {
                if (legacy.empty() || legacy == target) continue;
                if (fs::exists(legacy, ec) && fs::file_size(legacy, ec) > 0) {
                    fs::copy_file(legacy, target, fs::copy_options::skip_existing, ec);
                    fs::path wal = legacy.wstring() + L"-wal";
                    fs::path shm = legacy.wstring() + L"-shm";
                    if (fs::exists(wal, ec)) fs::copy_file(wal, target.wstring() + L"-wal", fs::copy_options::skip_existing, ec);
                    if (fs::exists(shm, ec)) fs::copy_file(shm, target.wstring() + L"-shm", fs::copy_options::skip_existing, ec);
                    break;
                }
            }
        }
        return WideToUtf8Path(target.wstring());
    }
    return filename;
}

} // namespace BurnMail::WinCommon
