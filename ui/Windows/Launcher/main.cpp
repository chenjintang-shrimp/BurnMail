#include "../Common/UiSwitcher.h"
#include "../../Common/BurnMailUriHelper.h"

#include <cstdio>
#include <cwchar>
#include <string>

using namespace BurnMail::Windows;

static std::wstring GetSelfExecutablePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0) ? std::wstring(buf, n) : std::wstring{};
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    bool has_ui_override   = false;
    bool no_save           = false;
    bool print_target      = false;
    bool register_only     = false;
    UiEra requested_era    = LoadPreferredEra();
    DWORD wait_pid         = 0;
    std::wstring deep_link_uri;

    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if ((arg == L"--ui" || arg == L"-u") && i + 1 < argc) {
                requested_era = ParseUiEraKey(argv[++i]);
                has_ui_override = true;
            } else if (arg == L"--no-save") {
                no_save = true;
            } else if (arg == L"--wait-pid" && i + 1 < argc) {
                wait_pid = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
            } else if (arg == L"--print-target") {
                print_target = true;
            } else if (arg == L"--register-protocol") {
                register_only = true;
            } else if (BurnMail::Uri::IsBurnMailUriArgW(arg)) {
                deep_link_uri = arg;
            }
        }
        LocalFree(argv);
    }

    // Keep per-user HKCU\Software\Classes\burnmail protocol pointing to this launcher (no admin needed)
    std::wstring self_exe = GetSelfExecutablePath();
    bool reg_ok = BurnMail::Uri::RegisterWindowsUrlProtocol(self_exe);
    if (register_only) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* fp = nullptr;
            freopen_s(&fp, "CONOUT$", "w", stdout);
        }
        std::wprintf(L"protocol=burnmail registered=%ls launcher=%ls\n",
            reg_ok ? L"true" : L"false", self_exe.c_str());
        std::fflush(stdout);
        return reg_ok ? 0 : 1;
    }

    if (has_ui_override && !no_save) {
        SavePreferredEra(requested_era);
    }

    // Wait smoothly for the previous UI process to genuinely exit & release SQLite locks
    if (wait_pid != 0 && wait_pid != GetCurrentProcessId()) {
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, wait_pid);
        if (hp) {
            WaitForSingleObject(hp, 5000);
            CloseHandle(hp);
        }
    }

    UiEra concrete = (requested_era == UiEra::Auto) ? DetectOsDefaultEra() : requested_era;
    std::wstring exe_path = ResolveEraExecutable(concrete);

    // Graceful fallback order (handles both Win10+ full pack and Win7-8.1 Aero/Metro pack)
    if (exe_path.empty()) {
        const UiEra fallbacks[] = {
            UiEra::Fluent2, UiEra::Fluent1, UiEra::Qt, UiEra::Cmp, UiEra::Metro, UiEra::Aero
        };
        for (UiEra fb : fallbacks) {
            if (fb == concrete) continue;
            exe_path = ResolveEraExecutable(fb);
            if (!exe_path.empty()) {
                concrete = fb;
                break;
            }
        }
    }

    if (print_target) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* fp = nullptr;
            freopen_s(&fp, "CONOUT$", "w", stdout);
        }
        std::wprintf(L"preferred=%ls concrete=%ls exe=%ls\n",
            UiEraKey(requested_era), UiEraKey(concrete), exe_path.c_str());
        std::fflush(stdout);
        return exe_path.empty() ? 2 : 0;
    }

    if (exe_path.empty()) {
        MessageBoxW(
            nullptr,
            L"Could not find any BurnMail UI executable.\n\n"
            L"Supported --ui values:\n"
            L"  auto | aero | metro | fluent1 | fluent2 | qt | cmp\n\n"
            L"Build one with xmake first (or keep BurnMail.exe inside the release bundle).",
            L"BurnMail Launcher",
            MB_OK | MB_ICONERROR
        );
        return 1;
    }

    std::wstring launch_args;
    if (!deep_link_uri.empty()) {
        launch_args = L"\"" + deep_link_uri + L"\"";
    }
    if (!LaunchProcessDetached(exe_path, launch_args)) {
        std::wstring msg = L"Failed to start:\n" + exe_path;
        MessageBoxW(nullptr, msg.c_str(), L"BurnMail Launcher", MB_OK | MB_ICONERROR);
        return 1;
    }
    return 0;
}
