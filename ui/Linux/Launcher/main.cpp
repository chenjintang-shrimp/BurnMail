#include "../Common/LinuxUiSwitcher.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace BurnMail::Linux;

int main(int argc, char** argv) {
    bool has_ui_override = false;
    bool no_save         = false;
    bool print_target    = false;
    UiEra requested_era  = LoadPreferredEra();
    pid_t wait_pid       = 0;
    std::vector<std::string> pass_args;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "--ui" || arg == "-u") && i + 1 < argc) {
            requested_era = ParseUiEraKey(argv[++i]);
            has_ui_override = true;
        } else if (arg == "--no-save") {
            no_save = true;
        } else if (arg == "--wait-pid" && i + 1 < argc) {
            wait_pid = static_cast<pid_t>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--print-target") {
            print_target = true;
        } else {
            pass_args.push_back(std::move(arg));
        }
    }

    if (has_ui_override && !no_save) {
        SavePreferredEra(requested_era);
    }

    if (wait_pid > 0) {
        WaitForPidExit(wait_pid, 5000);
    }

    UiEra concrete = (requested_era == UiEra::Auto) ? DetectDesktopDefaultEra() : requested_era;
    std::string exe_path = ResolveEraExecutable(concrete);

    if (exe_path.empty()) {
        const UiEra fallbacks[] = { UiEra::Gnome, UiEra::Kde, UiEra::Cmp };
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
        std::printf("preferred=%s concrete=%s exe=%s\n",
            UiEraKey(requested_era), UiEraKey(concrete), exe_path.c_str());
        std::fflush(stdout);
        return exe_path.empty() ? 2 : 0;
    }

    if (exe_path.empty()) {
        std::fprintf(stderr,
            "BurnMail: no Linux frontend executable found.\n"
            "Supported --ui values: auto | gnome | kde | cmp\n");
        return 1;
    }

    // Build LD_LIBRARY_PATH and exec target directly (replaces launcher process cleanly)
    std::string ld_path = BuildLibraryPathForTarget(exe_path);
    if (!ld_path.empty()) {
        ::setenv("LD_LIBRARY_PATH", ld_path.c_str(), 1);
    }
    std::vector<char*> child_argv;
    child_argv.reserve(pass_args.size() + 2);
    child_argv.push_back(const_cast<char*>(exe_path.c_str()));
    for (const auto& a : pass_args) {
        child_argv.push_back(const_cast<char*>(a.c_str()));
    }
    child_argv.push_back(nullptr);
    ::execv(exe_path.c_str(), child_argv.data());
    std::perror("BurnMail: execv failed");
    return 127;
}
