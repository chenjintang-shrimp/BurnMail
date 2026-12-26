#include "../Common/UiSwitcher.h"

#include <cstdio>
#include <cwchar>
#include <string>

using namespace BurnMail::Windows;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    bool has_ui_override = false;
    bool no_save         = false;
    bool print_target    = false;
    UiEra requested_era  = LoadPreferredEra();
    DWORD wait_pid       = 0;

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
            }
        }
        LocalFree(argv);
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

    if (!LaunchProcessDetached(exe_path)) {
        std::wstring msg = L"Failed to start:\n" + exe_path;
        MessageBoxW(nullptr, msg.c_str(), L"BurnMail Launcher", MB_OK | MB_ICONERROR);
        return 1;
    }
    return 0;
}
