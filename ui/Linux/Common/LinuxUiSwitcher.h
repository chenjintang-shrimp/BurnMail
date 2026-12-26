#pragma once

#include <sys/stat.h>
#include <sys/types.h>
#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace BurnMail::Linux {

enum class UiEra : int {
    Auto  = 0,
    Gnome = 1,
    Kde   = 2,
    Cmp   = 3
};

inline constexpr int kUiEraCount = 4;

inline const char* UiEraKey(UiEra era) {
    switch (era) {
        case UiEra::Gnome: return "gnome";
        case UiEra::Kde:   return "kde";
        case UiEra::Cmp:   return "cmp";
        default:           return "auto";
    }
}

inline const char* UiEraDisplayName(UiEra era) {
    switch (era) {
        case UiEra::Gnome: return "GNOME Adwaita (GTK 4)";
        case UiEra::Kde:   return "KDE Breeze (Qt 6)";
        case UiEra::Cmp:   return "Material (Compose)";
        default:           return "Auto (Match Desktop)";
    }
}

inline std::string LowerCopy(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline UiEra ParseUiEraKey(std::string_view raw) {
    std::string s = LowerCopy(raw);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s == "gnome" || s == "adwaita" || s == "gtk" || s == "gtk4") return UiEra::Gnome;
    if (s == "kde" || s == "breeze" || s == "qt" || s == "qt6" || s == "qtbreeze") return UiEra::Kde;
    if (s == "cmp" || s == "compose" || s == "md2" || s == "md3" || s == "md3e" || s == "material") return UiEra::Cmp;
    return UiEra::Auto;
}

inline UiEra DetectDesktopDefaultEra() {
    const char* cur = std::getenv("XDG_CURRENT_DESKTOP");
    const char* ses = std::getenv("DESKTOP_SESSION");
    std::string de = LowerCopy(cur ? cur : "");
    de.push_back(' ');
    de += LowerCopy(ses ? ses : "");
    if (de.find("kde") != std::string::npos || de.find("plasma") != std::string::npos) {
        return UiEra::Kde;
    }
    if (de.find("gnome") != std::string::npos) {
        return UiEra::Gnome;
    }
    return UiEra::Gnome;
}

inline std::string LauncherConfigPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path dir;
    if (xdg && xdg[0]) {
        dir = std::filesystem::path(xdg) / "burnmail";
    } else {
        const char* home = std::getenv("HOME");
        dir = std::filesystem::path(home ? home : ".") / ".config" / "burnmail";
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / "launcher.conf").string();
}

inline UiEra LoadPreferredEra() {
    std::ifstream ifs(LauncherConfigPath());
    if (!ifs.is_open()) return UiEra::Auto;
    std::string line;
    std::getline(ifs, line);
    return ParseUiEraKey(line);
}

inline void SavePreferredEra(UiEra era) {
    std::ofstream ofs(LauncherConfigPath(), std::ios::trunc);
    if (!ofs.is_open()) return;
    ofs << UiEraKey(era) << '\n';
}

inline bool IsExecutableFile(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return false;
    return ::access(p.c_str(), X_OK) == 0;
}

inline std::string GetCurrentExeDir() {
    char buf[PATH_MAX]{};
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    return std::filesystem::path(buf).parent_path().string();
}

inline std::string FindRepoRoot(const std::string& start_dir) {
    if (start_dir.empty()) return {};
    std::filesystem::path cur(start_dir);
    for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(cur / "xmake.lua", ec)) {
            return cur.string();
        }
        auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = parent;
    }
    return {};
}

inline std::vector<std::string> CandidateRoots(const std::string& base_dir) {
    std::vector<std::string> roots;
    auto push_unique = [&](const std::string& r) {
        if (r.empty()) return;
        if (std::find(roots.begin(), roots.end(), r) == roots.end()) {
            roots.push_back(r);
        }
    };
    if (const char* appdir = std::getenv("APPDIR"); appdir && appdir[0]) {
        push_unique(appdir);
    }
    push_unique(base_dir);
    if (!base_dir.empty()) {
        std::filesystem::path p(base_dir);
        auto p1 = p.parent_path();
        if (p1 != p) {
            push_unique(p1.string());
            auto p2 = p1.parent_path();
            if (p2 != p1) push_unique(p2.string());
        }
    }
    return roots;
}

inline std::string ResolveEraExecutable(UiEra concrete_era, const std::string& base_dir = GetCurrentExeDir()) {
    if (concrete_era == UiEra::Auto) concrete_era = DetectDesktopDefaultEra();

    std::vector<std::string> rels;
    std::string repo_rel_release;
    std::string repo_rel_debug;

    switch (concrete_era) {
        case UiEra::Kde:
            rels = {
                "BurnMail.Breeze",
                "kde/BurnMail.Breeze",
                "qt/BurnMail.Breeze"
            };
            repo_rel_release = "build/linux/x86_64/release/BurnMail.Breeze";
            repo_rel_debug   = "build/linux/x86_64/debug/BurnMail.Breeze";
            break;
        case UiEra::Cmp:
            rels = {
                "cmp/BurnMail/bin/BurnMail",
                "cmp/bin/BurnMail",
                "cmp/BurnMail"
            };
            repo_rel_release = "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main-release/app/BurnMail/bin/BurnMail";
            repo_rel_debug   = "ui/ComposeMultiplatform/composeApp/build/compose/binaries/main/app/BurnMail/bin/BurnMail";
            break;
        case UiEra::Gnome:
        default:
            rels = {
                "BurnMail.Gnome",
                "gnome/BurnMail.Gnome"
            };
            repo_rel_release = "build/linux/x86_64/release/BurnMail.Gnome";
            repo_rel_debug   = "build/linux/x86_64/debug/BurnMail.Gnome";
            break;
    }

    for (const auto& root : CandidateRoots(base_dir)) {
        for (const auto& rel : rels) {
            std::filesystem::path p = std::filesystem::path(root) / rel;
            if (IsExecutableFile(p)) {
                return p.string();
            }
        }
    }

    std::string repo = FindRepoRoot(base_dir);
    if (!repo.empty()) {
        std::filesystem::path r1 = std::filesystem::path(repo) / repo_rel_release;
        if (IsExecutableFile(r1)) return r1.string();
        std::filesystem::path r2 = std::filesystem::path(repo) / repo_rel_debug;
        if (IsExecutableFile(r2)) return r2.string();
    }
    return {};
}

inline std::string ResolveLauncherExecutable(const std::string& base_dir = GetCurrentExeDir()) {
    for (const auto& root : CandidateRoots(base_dir)) {
        for (const char* rel : { "BurnMail", "usr/bin/BurnMail" }) {
            std::filesystem::path p = std::filesystem::path(root) / rel;
            // Skip matching CMP's app-image executable inside cmp/BurnMail/bin/BurnMail
            std::string ps = LowerCopy(p.string());
            if (ps.find("/cmp/") != std::string::npos) continue;
            if (IsExecutableFile(p)) return p.string();
        }
    }
    std::string repo = FindRepoRoot(base_dir);
    if (!repo.empty()) {
        std::filesystem::path r1 = std::filesystem::path(repo) / "build/linux/x86_64/release/BurnMail";
        if (IsExecutableFile(r1)) return r1.string();
        std::filesystem::path r2 = std::filesystem::path(repo) / "build/linux/x86_64/debug/BurnMail";
        if (IsExecutableFile(r2)) return r2.string();
    }
    return {};
}

inline std::string BuildLibraryPathForTarget(const std::string& exe_path) {
    std::vector<std::string> dirs;
    auto push_dir = [&](const std::string& d) {
        if (d.empty()) return;
        std::error_code ec;
        if (!std::filesystem::is_directory(d, ec)) return;
        if (std::find(dirs.begin(), dirs.end(), d) == dirs.end()) dirs.push_back(d);
    };

    if (const char* appdir = std::getenv("APPDIR"); appdir && appdir[0]) {
        push_dir(std::string(appdir) + "/lib");
        push_dir(std::string(appdir) + "/usr/lib");
    }
    std::filesystem::path target_dir = std::filesystem::path(exe_path).parent_path();
    push_dir(target_dir.string());
    push_dir((target_dir.parent_path() / "lib").string());

    std::string out;
    for (size_t i = 0; i < dirs.size(); ++i) {
        if (i > 0) out.push_back(':');
        out += dirs[i];
    }
    if (const char* existing = std::getenv("LD_LIBRARY_PATH"); existing && existing[0]) {
        if (!out.empty()) out.push_back(':');
        out += existing;
    }
    return out;
}

inline bool LaunchDetached(const std::string& exe_path, const std::vector<std::string>& args = {}) {
    if (exe_path.empty() || !IsExecutableFile(exe_path)) return false;
    std::string ld_path = BuildLibraryPathForTarget(exe_path);

    pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        ::setsid();
        if (!ld_path.empty()) {
            ::setenv("LD_LIBRARY_PATH", ld_path.c_str(), 1);
        }
        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char*>(exe_path.c_str()));
        for (const auto& a : args) {
            argv.push_back(const_cast<char*>(a.c_str()));
        }
        argv.push_back(nullptr);
        ::execv(exe_path.c_str(), argv.data());
        ::_exit(127);
    }
    return true;
}

inline void WaitForPidExit(pid_t pid, int timeout_ms = 5000) {
    if (pid <= 0 || pid == ::getpid()) return;
    int waited = 0;
    while (waited < timeout_ms) {
        if (::kill(pid, 0) != 0 && errno == ESRCH) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        waited += 50;
    }
}

/**
 * Saves preference to `~/.config/burnmail/launcher.conf` and spawns
 * `BurnMail --ui <era> --wait-pid <pid>`. When `*out_should_exit` is true,
 * the caller MUST shut down its tray/D-Bus registration and genuinely quit
 * so the launcher hands off cleanly after SQLite locks are released.
 */
inline bool SwitchUiAndRestart(
    UiEra requested_era,
    UiEra current_era,
    bool* out_should_exit = nullptr)
{
    if (out_should_exit) *out_should_exit = false;
    SavePreferredEra(requested_era);
    UiEra concrete = (requested_era == UiEra::Auto) ? DetectDesktopDefaultEra() : requested_era;
    if (concrete == current_era) {
        return true;
    }

    std::string target_exe = ResolveEraExecutable(concrete);
    if (target_exe.empty()) {
        return false;
    }

    std::string launcher = ResolveLauncherExecutable();
    bool launched = false;
    if (!launcher.empty()) {
        launched = LaunchDetached(launcher, {
            "--ui", UiEraKey(requested_era),
            "--wait-pid", std::to_string(static_cast<long long>(::getpid()))
        });
    } else {
        launched = LaunchDetached(target_exe);
    }

    if (launched && out_should_exit) {
        *out_should_exit = true;
    }
    return launched;
}

} // namespace BurnMail::Linux
