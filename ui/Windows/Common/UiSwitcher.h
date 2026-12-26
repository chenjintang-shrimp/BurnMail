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
    Fluent2 = 4,
    Qt      = 5,
    Cmp     = 6
};

inline constexpr int kUiEraCount = 7;

inline const wchar_t* UiEraKey(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"aero";
        case UiEra::Metro:   return L"metro";
        case UiEra::Fluent1: return L"fluent1";
        case UiEra::Fluent2: return L"fluent2";
        case UiEra::Qt:      return L"qt";
        case UiEra::Cmp:     return L"cmp";
        default:             return L"auto";
    }
}

inline const wchar_t* UiEraDisplayName(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"Windows 7 Aero";
        case UiEra::Metro:   return L"Windows 8 Metro";
        case UiEra::Fluent1: return L"Windows 10 Fluent 1.0";
        case UiEra::Fluent2: return L"Windows 11 Fluent 2.0";
        case UiEra::Qt:      return L"KDE Breeze (Qt 6)";
        case UiEra::Cmp:     return L"Material (Compose)";
        default:             return L"Auto (Match OS)";
    }
}

inline const wchar_t* UiEraShortName(UiEra era) {
    switch (era) {
        case UiEra::Aero:    return L"Aero";
        case UiEra::Metro:   return L"Metro";
        case UiEra::Fluent1: return L"Win10";
        case UiEra::Fluent2: return L"Win11";
        case UiEra::Qt:      return L"Qt";
        case UiEra::Cmp:     return L"CMP";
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
    if (s == L"qt" || s == L"breeze" || s == L"kde" || s == L"qtbreeze") return UiEra::Qt;
    if (s == L"cmp" || s == L"compose" || s == L"md2" || s == L"md3" || s == L"md3e" || s == L"material") return UiEra::Cmp;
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
    for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
        if (FileExistsW(cur + L"\\xmake.lua")) return cur;
        size_t pos = cur.find_last_of(L"\\/");
        if (pos == std::wstring::npos || pos <= 2) break;
        cur.resize(pos);
    }
    return {};
}

inline std::wstring ParentDirW(const std::wstring& dir) {
    size_t pos = dir.find_last_of(L"\\/");
    return (pos != std::wstring::npos && pos > 2) ? dir.substr(0, pos) : std::wstring{};
}

inline std::wstring ResolveEraExecutable(UiEra concrete_era, const std::wstring& base_dir = GetCurrentExeDir()) {
    if (concrete_era == UiEra::Auto) concrete_era = DetectOsDefaultEra();

    const wchar_t* exe_name = L"BurnMail.Fluent2.exe";
    const wchar_t* alt_exe  = nullptr;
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
        case UiEra::Qt:
            exe_name         = L"BurnMail.Breeze.exe";
            sub_dir          = L"qt";
            repo_rel_release = L"build\\windows\\x64\\release\\BurnMail.Breeze.exe";
            repo_rel_debug   = L"build\\windows\\x64\\debug\\BurnMail.Breeze.exe";
            break;
        case UiEra::Cmp:
            exe_name         = L"BurnMail.CMP.exe";
            alt_exe          = L"BurnMail.exe";
            sub_dir          = L"cmp";
            repo_rel_release = L"ui\\ComposeMultiplatform\\composeApp\\build\\compose\\binaries\\main\\app\\BurnMail\\BurnMail.exe";
            repo_rel_debug   = L"ui\\ComposeMultiplatform\\composeApp\\build\\compose\\binaries\\main-release\\app\\BurnMail\\BurnMail.exe";
            break;
        case UiEra::Fluent2:
        default:
            break;
    }

    auto probe_dir = [&](const std::wstring& root) -> std::wstring {
        if (root.empty()) return {};
        std::wstring p0 = root + L"\\" + exe_name;
        if (FileExistsW(p0)) return p0;
        std::wstring p1 = root + L"\\" + sub_dir + L"\\" + exe_name;
        if (FileExistsW(p1)) return p1;
        if (alt_exe) {
            std::wstring p2 = root + L"\\" + sub_dir + L"\\" + alt_exe;
            if (FileExistsW(p2)) return p2;
            std::wstring p3 = root + L"\\" + sub_dir + L"\\BurnMail\\" + alt_exe;
            if (FileExistsW(p3)) return p3;
            std::wstring p4 = root + L"\\" + sub_dir + L"\\bin\\" + alt_exe;
            if (FileExistsW(p4)) return p4;
        }
        return {};
    };

    // 1. Packaged layout next to launcher or sibling directory (when launched from another UI subdir)
    if (auto found = probe_dir(base_dir); !found.empty()) return found;
    std::wstring parent = ParentDirW(base_dir);
    if (auto found = probe_dir(parent); !found.empty()) return found;
    std::wstring grand = ParentDirW(parent);
    if (auto found = probe_dir(grand); !found.empty()) return found;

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
    // Prefer packaged root BurnMail.exe (skip matching ourselves inside cmp/ subdir)
    auto is_launcher_candidate = [](const std::wstring& p) {
        return FileExistsW(p);
    };
    std::wstring c1 = base_dir + L"\\BurnMail.exe";
    if (is_launcher_candidate(c1)) {
        // Avoid matching CMP's BurnMail.exe if called from inside cmp subdir
        std::wstring low = base_dir;
        for (auto& ch : low) ch = static_cast<wchar_t>(std::towlower(ch));
        if (low.size() < 4 || (low.substr(low.size() - 4) != L"\\cmp" && low.substr(low.size() - 4) != L"/cmp")) {
            return c1;
        }
    }
    std::wstring parent = ParentDirW(base_dir);
    if (!parent.empty()) {
        std::wstring c2 = parent + L"\\BurnMail.exe";
        if (is_launcher_candidate(c2)) return c2;
        std::wstring grand = ParentDirW(parent);
        if (!grand.empty()) {
            std::wstring c3 = grand + L"\\BurnMail.exe";
            if (is_launcher_candidate(c3)) return c3;
        }
    }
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

/**
 * Saves preference to Registry and spawns `BurnMail.exe --ui <era> --wait-pid <pid>`.
 *
 * IMPORTANT: Because all UI frontends hide to the system tray on WM_CLOSE, this helper
 * deliberately does NOT send WM_CLOSE. When `out_should_exit` is set to true, the caller
 * MUST set `really_quit_ = true`, shut down its tray icon, and genuinely terminate itself
 * so the launcher's `--wait-pid` returns immediately and releases SQLite locks cleanly!
 */
inline bool SwitchUiAndRestart(
    UiEra requested_era,
    UiEra current_era,
    bool* out_should_exit = nullptr)
{
    if (out_should_exit) *out_should_exit = false;
    SavePreferredEra(requested_era);
    UiEra target_concrete = (requested_era == UiEra::Auto) ? DetectOsDefaultEra() : requested_era;
    if (target_concrete == current_era) {
        return true; // Preference saved; already running the matching era.
    }

    std::wstring target_exe = ResolveEraExecutable(target_concrete);
    if (target_exe.empty()) {
        return false;
    }

    std::wstring launcher = ResolveLauncherExecutable();
    DWORD pid = GetCurrentProcessId();
    bool launched = false;
    if (!launcher.empty()) {
        std::wstring args = std::wstring(L"--ui ") + UiEraKey(requested_era) + L" --wait-pid " + std::to_wstring(pid);
        launched = LaunchProcessDetached(launcher, args);
    } else {
        launched = LaunchProcessDetached(target_exe);
    }

    if (launched && out_should_exit) {
        *out_should_exit = true;
    }
    return launched;
}

} // namespace BurnMail::Windows
