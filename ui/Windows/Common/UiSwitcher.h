#pragma once

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <string>
#include <string_view>

namespace BurnMail::Windows {

enum class UiEra : int {
    Auto    = 0,
    Aero    = 1,
    Metro   = 2,
    Fluent1 = 3,
    Fluent2 = 4
};

inline constexpr int kUiEraCount = 5;

inline const wchar_t* UiEraKey(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"aero";
        case UiEra::Metro:   return L"metro";
        case UiEra::Fluent1: return L"fluent1";
        case UiEra::Fluent2: return L"fluent2";
        default:             return L"auto";
    }
}

inline const wchar_t* UiEraDisplayName(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"Windows 7 Aero";
        case UiEra::Metro:   return L"Windows 8 Metro";
        case UiEra::Fluent1: return L"Windows 10 Fluent 1.0";
        case UiEra::Fluent2: return L"Windows 11 Fluent 2.0";
        default:             return L"Auto (Match OS)";
    }
}

inline const wchar_t* UiEraShortName(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"Aero";
        case UiEra::Metro:   return L"Metro";
        case UiEra::Fluent1: return L"Win10";
        case UiEra::Fluent2: return L"Win11";
        default:             return L"Auto";
    }
}

inline UiEra ParseUiEraKey(std::wstring_view raw) {
    std::wstring s(raw);
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    if (s == L"aero" || s == L"win7" || s == L"vista") return UiEra::Aero;
    if (s == L"metro" || s == L"win8" || s == L"win81") return UiEra::Metro;
    if (s == L"fluent1" || s == L"win10" || s == L"uwp") return UiEra::Fluent1;
    if (s == L"fluent2" || s == L"win11" || s == L"winui3") return UiEra::Fluent2;
    return UiEra::Auto;
}

inline UiEra DetectOsDefaultEra() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    DWORD major = 10, minor = 0, build = 22000;
    if (ntdll) {
        using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) {
            RTL_OSVERSIONINFOW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (fn(&vi) == 0) {
                major = vi.dwMajorVersion;
                minor = vi.dwMinorVersion;
                build = vi.dwBuildNumber;
            }
        }
    }
    if (major < 6 || (major == 6 && minor <= 1)) return UiEra::Aero;
    if (major == 6 && minor >= 2)                return UiEra::Metro;
    if (major == 10 && build < 22000)            return UiEra::Fluent1;
    return UiEra::Fluent2;
}

inline UiEra LoadPreferredEra() {
    wchar_t buf[64]{};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Launcher", L"PreferredUI",
                     RRF_RT_REG_SZ, nullptr, buf, &cb) == ERROR_SUCCESS) {
        return ParseUiEraKey(buf);
    }
    return UiEra::Auto;
}

inline void SavePreferredEra(UiEra era) {
    const wchar_t* val = UiEraKey(era);
    DWORD cb = static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Launcher", L"PreferredUI", REG_SZ, val, cb);
}

inline bool FileExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

inline std::wstring GetCurrentExeDir() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    std::wstring path(buf, n);
    size_t pos = path.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? path.substr(0, pos) : std::wstring{};
}

inline std::wstring FindRepoRoot(const std::wstring& start_dir) {
    std::wstring cur = start_dir;
    for (int depth = 0; depth < 7 && !cur.empty(); ++depth) {
        if (FileExistsW(cur + L"\\xmake.lua")) return cur;
        size_t pos = cur.find_last_of(L"\\/");
        if (pos == std::wstring::npos || pos <= 2) break;
        cur.resize(pos);
    }
    return {};
}

inline std::wstring ResolveEraExecutable(UiEra concrete_era, const std::wstring& base_dir = GetCurrentExeDir()) {
    if (concrete_era == UiEra::Auto) concrete_era = DetectOsDefaultEra();

    const wchar_t* exe_name = L"BurnMail.Fluent2.exe";
    const wchar_t* sub_dir  = L"fluent2";
    const wchar_t* repo_rel_release = L"ui\\Windows\\Fluent2\\bin\\x64\\Release\\BurnMail.Fluent2.exe";
    const wchar_t* repo_rel_debug   = L"ui\\Windows\\Fluent2\\bin\\x64\\Debug\\BurnMail.Fluent2.exe";

    switch (concrete_era) {
        case UiEra::Aero:
            exe_name         = L"BurnMail.Aero.exe";
            sub_dir          = L"aero";
            repo_rel_release = L"build\\windows\\x64\\release\\BurnMail.Aero.exe";
            repo_rel_debug   = L"build\\windows\\x64\\debug\\BurnMail.Aero.exe";
            break;
        case UiEra::Metro:
            exe_name         = L"BurnMail.Metro.exe";
            sub_dir          = L"metro";
            repo_rel_release = L"build\\windows\\x64\\release\\BurnMail.Metro.exe";
            repo_rel_debug   = L"build\\windows\\x64\\debug\\BurnMail.Metro.exe";
            break;
        case UiEra::Fluent1:
            exe_name         = L"BurnMail.Fluent1.exe";
            sub_dir          = L"fluent1";
            repo_rel_release = L"ui\\Windows\\Fluent1\\bin\\x64\\Release\\BurnMail.Fluent1.exe";
            repo_rel_debug   = L"ui\\Windows\\Fluent1\\bin\\x64\\Debug\\BurnMail.Fluent1.exe";
            break;
        case UiEra::Fluent2:
        default:
            break;
    }

    // 1. Packaged / flat directory layout next to launcher or sibling subdir
    std::wstring c1 = base_dir + L"\\" + exe_name;
    if (FileExistsW(c1)) return c1;
    std::wstring c2 = base_dir + L"\\" + sub_dir + L"\\" + exe_name;
    if (FileExistsW(c2)) return c2;
    size_t parent_slash = base_dir.find_last_of(L"\\/");
    if (parent_slash != std::wstring::npos && parent_slash > 2) {
        std::wstring parent = base_dir.substr(0, parent_slash);
        std::wstring c3 = parent + L"\\" + sub_dir + L"\\" + exe_name;
        if (FileExistsW(c3)) return c3;
    }

    // 2. Monorepo dev layout (discover xmake.lua upward)
    std::wstring root = FindRepoRoot(base_dir);
    if (!root.empty()) {
        std::wstring r1 = root + L"\\" + repo_rel_release;
        if (FileExistsW(r1)) return r1;
        std::wstring r2 = root + L"\\" + repo_rel_debug;
        if (FileExistsW(r2)) return r2;
    }
    return {};
}

inline std::wstring ResolveLauncherExecutable(const std::wstring& base_dir = GetCurrentExeDir()) {
    std::wstring c1 = base_dir + L"\\BurnMail.exe";
    if (FileExistsW(c1)) return c1;
    std::wstring root = FindRepoRoot(base_dir);
    if (!root.empty()) {
        std::wstring r1 = root + L"\\build\\windows\\x64\\release\\BurnMail.exe";
        if (FileExistsW(r1)) return r1;
        std::wstring r2 = root + L"\\build\\windows\\x64\\debug\\BurnMail.exe";
        if (FileExistsW(r2)) return r2;
    }
    return {};
}

inline bool LaunchProcessDetached(const std::wstring& exe_path, const std::wstring& args = L"") {
    if (exe_path.empty() || !FileExistsW(exe_path)) return false;
    std::wstring dir = exe_path;
    size_t pos = dir.find_last_of(L"\\/");
    if (pos != std::wstring::npos) dir.resize(pos);

    std::wstring cmdline = L"\"" + exe_path + L"\"";
    if (!args.empty()) cmdline += L" " + args;

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe_path.c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        dir.empty() ? nullptr : dir.c_str(), &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// Saves preference to Registry, spawns BurnMail.exe --ui <era> --wait-pid <pid> (or target exe directly),
// and closes current_hwnd when a UI switch requires restarting into a different binary.
inline bool SwitchUiAndRestart(UiEra requested_era, UiEra current_era, HWND current_hwnd) {
    SavePreferredEra(requested_era);
    UiEra target_concrete = (requested_era == UiEra::Auto) ? DetectOsDefaultEra() : requested_era;
    if (target_concrete == current_era) {
        return true; // Preference saved; already running the matching era!
    }

    std::wstring launcher = ResolveLauncherExecutable();
    DWORD pid = GetCurrentProcessId();
    bool launched = false;
    if (!launcher.empty()) {
        std::wstring args = std::wstring(L"--ui ") + UiEraKey(requested_era) + L" --wait-pid " + std::to_wstring(pid);
        launched = LaunchProcessDetached(launcher, args);
    }
    if (!launched) {
        std::wstring target_exe = ResolveEraExecutable(target_concrete);
        launched = LaunchProcessDetached(target_exe);
    }

    if (launched && current_hwnd) {
        PostMessageW(current_hwnd, WM_CLOSE, 0, 0);
    }
    return launched;
}

} // namespace BurnMail::Windows
