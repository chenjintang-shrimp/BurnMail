#include "burnmail/typst.h"

#include "core/error_util.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#  include <windows.h>
#else
#  if defined(__APPLE__)
#    include <TargetConditionals.h>
#  endif
#  include <fcntl.h>
#  include <poll.h>
#  include <signal.h>
#  include <sys/wait.h>
#  include <unistd.h>
#endif

namespace bm {
namespace {

namespace fs = std::filesystem;

std::atomic<uint64_t> g_temp_seq{ 1 };

std::string NormalizeSlashes(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

bool HasPackagePrefix(std::string_view spec) {
    return !spec.empty() && spec[0] == '@';
}

bool HasUserPageSetup(std::string_view src) {
    return src.find("#set page(") != std::string_view::npos ||
           src.find("#set page ") != std::string_view::npos ||
           src.find("set page(") != std::string_view::npos;
}

std::string MakePagedPreamble(bool dark) {
    if (dark) {
        return "#set page(width: 620pt, height: auto, margin: 14pt, fill: rgb(\"#1e1e1e\"))\n"
               "#set text(size: 11pt, fill: rgb(\"#f0f0f0\"))\n";
    }
    return "#set page(width: 620pt, height: auto, margin: 14pt, fill: white)\n"
           "#set text(size: 11pt, fill: rgb(\"#1e1e1e\"))\n";
}

bool ReadFileBytes(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    ifs.seekg(0, std::ios::end);
    auto sz = ifs.tellg();
    if (sz < 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return ifs.good() || ifs.eof();
}

bool ParsePngDimensions(const std::vector<uint8_t>& png, uint32_t& out_w, uint32_t& out_h) {
    if (png.size() < 24) return false;
    static constexpr uint8_t kSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (std::memcmp(png.data(), kSig, 8) != 0) return false;
    auto be32 = [&](size_t off) -> uint32_t {
        return (static_cast<uint32_t>(png[off]) << 24) |
               (static_cast<uint32_t>(png[off + 1]) << 16) |
               (static_cast<uint32_t>(png[off + 2]) << 8) |
               static_cast<uint32_t>(png[off + 3]);
    };
    out_w = be32(16);
    out_h = be32(20);
    return out_w > 0 && out_h > 0;
}

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::wstring QuoteWinArg(const std::wstring& arg) {
    if (arg.empty()) return L"\"\"";
    bool need = arg.find_first_of(L" \t\"") != std::wstring::npos;
    if (!need) return arg;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++bs;
        } else if (c == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
            bs = 0;
        } else {
            if (bs > 0) { out.append(bs, L'\\'); bs = 0; }
            out.push_back(c);
        }
    }
    if (bs > 0) out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}
#endif

struct ProcResult {
    bool        launched = false;
    int         exit_code = -1;
    std::string stdout_str;
    std::string stderr_str;
};

ProcResult RunProcess(const std::string& bin, const std::vector<std::string>& args, int32_t timeout_ms) {
    ProcResult res;
#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE out_r = nullptr, out_w = nullptr;
    HANDLE err_r = nullptr, err_w = nullptr;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) return res;
    if (!CreatePipe(&err_r, &err_w, &sa, 0)) {
        CloseHandle(out_r); CloseHandle(out_w);
        return res;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmdline = QuoteWinArg(Utf8ToWide(bin));
    for (const auto& a : args) {
        cmdline += L" ";
        cmdline += QuoteWinArg(Utf8ToWide(a));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = out_w;
    si.hStdError  = err_w;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
    cmd_buf.push_back(L'\0');

    BOOL ok = CreateProcessW(
        nullptr, cmd_buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
        nullptr, nullptr, &si, &pi
    );
    CloseHandle(out_w);
    CloseHandle(err_w);

    if (!ok) {
        CloseHandle(out_r);
        CloseHandle(err_r);
        return res;
    }
    res.launched = true;

    auto read_all = [](HANDLE h, std::string& dst) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
            dst.append(buf, n);
        }
    };

    DWORD wait_ms = timeout_ms > 0 ? static_cast<DWORD>(timeout_ms) : 15000u;
    DWORD wr = WaitForSingleObject(pi.hProcess, wait_ms);
    if (wr == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 124);
        res.exit_code = 124;
    } else {
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        res.exit_code = static_cast<int>(code);
    }

    read_all(out_r, res.stdout_str);
    read_all(err_r, res.stderr_str);

    CloseHandle(out_r);
    CloseHandle(err_r);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    (void)bin;
    (void)args;
    (void)timeout_ms;
    res.launched = false;
    res.stderr_str = "External CLI subprocesses are unavailable on iOS";
#else
    int out_pipe[2]{ -1, -1 };
    int err_pipe[2]{ -1, -1 };
    if (::pipe(out_pipe) != 0) return res;
    if (::pipe(err_pipe) != 0) {
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        return res;
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        ::close(err_pipe[0]); ::close(err_pipe[1]);
        return res;
    }
    if (pid == 0) {
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]); ::close(out_pipe[1]);
        ::close(err_pipe[0]); ::close(err_pipe[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char*>(bin.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(bin.c_str(), argv.data());
        ::_exit(127);
    }

    res.launched = true;
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    ::fcntl(out_pipe[0], F_SETFL, O_NONBLOCK);
    ::fcntl(err_pipe[0], F_SETFL, O_NONBLOCK);

    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 15000);
    bool out_open = true, err_open = true;
    bool timed_out = false;
    char buf[4096];

    while (out_open || err_open) {
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            timed_out = true;
            ::kill(pid, SIGKILL);
            break;
        }
        int rem_ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
        struct pollfd fds[2]{};
        int nfds = 0;
        int out_idx = -1, err_idx = -1;
        if (out_open) { out_idx = nfds; fds[nfds++] = { out_pipe[0], POLLIN, 0 }; }
        if (err_open) { err_idx = nfds; fds[nfds++] = { err_pipe[0], POLLIN, 0 }; }
        int pr = ::poll(fds, nfds, std::min(rem_ms, 200));
        if (pr > 0) {
            if (out_idx >= 0 && (fds[out_idx].revents & (POLLIN | POLLHUP))) {
                ssize_t n = ::read(out_pipe[0], buf, sizeof(buf));
                if (n > 0) res.stdout_str.append(buf, static_cast<size_t>(n));
                else out_open = false;
            }
            if (err_idx >= 0 && (fds[err_idx].revents & (POLLIN | POLLHUP))) {
                ssize_t n = ::read(err_pipe[0], buf, sizeof(buf));
                if (n > 0) res.stderr_str.append(buf, static_cast<size_t>(n));
                else err_open = false;
            }
        }
    }

    ::close(out_pipe[0]);
    ::close(err_pipe[0]);

    int status = 0;
    ::waitpid(pid, &status, 0);
    if (timed_out) res.exit_code = 124;
    else if (WIFEXITED(status)) res.exit_code = WEXITSTATUS(status);
    else res.exit_code = 1;
    if (res.exit_code == 127) res.launched = false;
#endif
    return res;
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string PathToUtf8(const fs::path& p) {
#if defined(_WIN32)
    std::wstring w = p.wstring();
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
#else
    return p.string();
#endif
}

fs::path Utf8ToPath(std::string_view sv) {
#if defined(_WIN32)
    return fs::path(Utf8ToWide(std::string(sv)));
#else
    return fs::path(std::string(sv));
#endif
}

bool IsExecutableFile(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return false;
#if defined(_WIN32)
    std::string ext = ToLowerAscii(PathToUtf8(p.extension()));
    return ext == ".exe" || ext == ".cmd" || ext == ".bat" || ext == ".com" || ext.empty();
#else
    return ::access(p.c_str(), X_OK) == 0;
#endif
}

bool TryExactTypstInDir(const fs::path& dir, fs::path& out) {
#if defined(_WIN32)
    for (const char* name : { "typst.exe", "typst.cmd", "typst" }) {
        fs::path cand = dir / name;
        if (IsExecutableFile(cand)) { out = cand; return true; }
    }
#else
    fs::path cand = dir / "typst";
    if (IsExecutableFile(cand)) { out = cand; return true; }
#endif
    return false;
}

bool TryPrefixTypstInDir(const fs::path& dir, fs::path& out) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return false;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::string fn = ToLowerAscii(PathToUtf8(entry.path().filename()));
        if (fn.rfind("typst-", 0) != 0 && fn.rfind("typst_", 0) != 0) continue;
#if defined(_WIN32)
        std::string ext = ToLowerAscii(PathToUtf8(entry.path().extension()));
        if (ext != ".exe" && ext != ".cmd" && ext != ".bat") continue;
#endif
        if (IsExecutableFile(entry.path())) { out = entry.path(); return true; }
    }
    return false;
}

bool FindTypstInTree(const fs::path& root, fs::path& out) {
    std::error_code ec;
    if (root.empty() || !fs::exists(root, ec) || !fs::is_directory(root, ec)) return false;
    if (TryExactTypstInDir(root, out)) return true;
    if (TryExactTypstInDir(root / "bin", out)) return true;

    std::vector<fs::path> subdirs;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (ec) break;
        if (entry.is_directory(ec)) subdirs.push_back(entry.path());
    }
    std::sort(subdirs.begin(), subdirs.end());

    for (const auto& sd : subdirs) {
        if (TryExactTypstInDir(sd, out)) return true;
        if (TryExactTypstInDir(sd / "bin", out)) return true;
    }
    if (TryPrefixTypstInDir(root, out)) return true;
    for (const auto& sd : subdirs) {
        if (TryPrefixTypstInDir(sd, out)) return true;
        if (TryPrefixTypstInDir(sd / "bin", out)) return true;
    }
    return false;
}

bool ResolveExplicitTypst(const fs::path& cand, fs::path& out) {
    std::error_code ec;
    if (cand.empty()) return false;
    if (IsExecutableFile(cand)) {
        out = fs::weakly_canonical(cand, ec);
        if (ec || out.empty()) out = cand;
        return true;
    }
#if defined(_WIN32)
    if (cand.extension().empty()) {
        fs::path with_exe = cand;
        with_exe += L".exe";
        if (IsExecutableFile(with_exe)) {
            out = fs::weakly_canonical(with_exe, ec);
            if (ec || out.empty()) out = with_exe;
            return true;
        }
    }
#endif
    if (fs::exists(cand, ec) && fs::is_directory(cand, ec)) {
        fs::path found;
        if (FindTypstInTree(cand, found)) {
            out = fs::weakly_canonical(found, ec);
            if (ec || out.empty()) out = found;
            return true;
        }
    }
    return false;
}

fs::path GetTypstExeDir() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (n > 0 && n < std::size(buf)) return fs::path(std::wstring(buf, n)).parent_path();
    return {};
#else
    char buf[4096]{};
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = '\0'; return fs::path(buf).parent_path(); }
    return {};
#endif
}

bool FindTypstInBundledTools(fs::path& out) {
    std::vector<fs::path> roots;
    std::unordered_set<std::string> seen;
    std::error_code ec;

    auto add_pair = [&](const fs::path& base) {
        if (base.empty()) return;
        for (const char* tdir : { "Tools", "tools" }) {
            for (const char* sub : { "typst", "lsp" }) {
                fs::path p = base / tdir / sub;
                fs::path norm = fs::weakly_canonical(p, ec);
                if (ec || norm.empty()) norm = p.lexically_normal();
                std::string key = ToLowerAscii(PathToUtf8(norm));
                if (seen.insert(key).second) roots.push_back(norm);
            }
        }
    };

    fs::path cwd = fs::current_path(ec);
    if (!cwd.empty()) add_pair(cwd);

    fs::path exe_dir = GetTypstExeDir();
    if (!exe_dir.empty()) {
        fs::path cur = exe_dir;
        for (int d = 0; d < 5 && !cur.empty(); ++d) {
            add_pair(cur);
            fs::path parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }

    for (const auto& r : roots) {
        fs::path found;
        if (FindTypstInTree(r, found)) {
            out = fs::weakly_canonical(found, ec);
            if (ec || out.empty()) out = found;
            return true;
        }
    }
    return false;
}

bool FindTypstBinaryResolved(const char* override_bin, std::string& out_path) {
    fs::path resolved;
    // 1. Explicit override (file or directory)
    if (override_bin && override_bin[0] != '\0') {
        if (ResolveExplicitTypst(Utf8ToPath(override_bin), resolved)) {
            out_path = PathToUtf8(resolved);
            return true;
        }
        out_path = override_bin;
        return false;
    }

    // 2. Env overrides
    for (const char* env_name : { "BURNMAIL_TYPST_BIN", "BURNMAIL_TYPST_PATH" }) {
        const char* val = std::getenv(env_name);
        if (val && val[0] && ResolveExplicitTypst(Utf8ToPath(val), resolved)) {
            out_path = PathToUtf8(resolved);
            return true;
        }
    }

    // 3. System PATH
#if defined(_WIN32)
    {
        wchar_t buf[MAX_PATH * 4]{};
        DWORD n = SearchPathW(nullptr, L"typst", L".exe", static_cast<DWORD>(std::size(buf)), buf, nullptr);
        if (n > 0 && n < std::size(buf)) {
            out_path = PathToUtf8(fs::path(std::wstring(buf, n)));
            return true;
        }
    }
#else
    {
        const char* path_env = std::getenv("PATH");
        if (path_env && path_env[0]) {
            std::string_view pv(path_env);
            size_t start = 0;
            while (start <= pv.size()) {
                size_t colon = pv.find(':', start);
                std::string_view dir = (colon == std::string_view::npos) ? pv.substr(start) : pv.substr(start, colon - start);
                if (!dir.empty()) {
                    std::string cand = std::string(dir) + "/typst";
                    if (::access(cand.c_str(), X_OK) == 0) {
                        out_path = std::move(cand);
                        return true;
                    }
                }
                if (colon == std::string_view::npos) break;
                start = colon + 1;
            }
        }
    }
#endif

    // 4. Bundled ./Tools/typst/* and <exe_dir>/Tools/typst/* (plus ./Tools/lsp/*)
    if (FindTypstInBundledTools(resolved)) {
        out_path = PathToUtf8(resolved);
        return true;
    }

    return false;
}

std::string FindTypstBinary(const char* override_bin) {
    std::string found;
    if (FindTypstBinaryResolved(override_bin, found)) return found;
    if (override_bin && override_bin[0] != '\0') return override_bin;
    return "typst";
}

std::string ResolveCrossWorkspaceImports(
    const std::string& source,
    const fs::path& working_dir,
    const std::vector<fs::path>& search_paths,
    const fs::path& compile_root,
    const fs::path& stage_dir,
    bool allow_external,
    std::unordered_map<std::string, fs::path>& staged_dirs_cache
) {
    if (!allow_external) return source;

    static const std::regex kImportRe(R"((#(?:import|include)\s+")([^"]+)("))");
    std::string result;
    result.reserve(source.size() + 128);

    std::sregex_iterator it(source.begin(), source.end(), kImportRe);
    std::sregex_iterator end;
    size_t last_pos = 0;

    std::error_code ec;
    fs::path norm_root = fs::weakly_canonical(compile_root, ec);
    if (ec) norm_root = compile_root;

    auto resolve_candidate = [&](const std::string& raw) -> fs::path {
        fs::path p(raw);
        if (p.is_absolute() && fs::exists(p, ec)) {
            return fs::weakly_canonical(p, ec);
        }
        if (!working_dir.empty()) {
            fs::path cand = working_dir / p;
            if (fs::exists(cand, ec)) return fs::weakly_canonical(cand, ec);
        }
        for (const auto& sp : search_paths) {
            fs::path cand = sp / p;
            if (fs::exists(cand, ec)) return fs::weakly_canonical(cand, ec);
        }
        return {};
    };

    for (; it != end; ++it) {
        const auto& m = *it;
        result.append(source, last_pos, static_cast<size_t>(m.position()) - last_pos);
        last_pos = static_cast<size_t>(m.position() + m.length());

        std::string prefix = m[1].str();
        std::string spec   = m[2].str();
        std::string suffix = m[3].str();

        if (HasPackagePrefix(spec)) {
            result += m.str();
            continue;
        }

        fs::path resolved = resolve_candidate(spec);
        if (resolved.empty()) {
            result += m.str();
            continue;
        }

        fs::path rel_to_root = fs::relative(resolved, norm_root, ec);
        bool same_root = !ec && !rel_to_root.empty();
        if (same_root) {
            std::string rel_s = NormalizeSlashes(rel_to_root.generic_string());
            if (rel_s.rfind("..", 0) == 0) same_root = false;
        }

        if (same_root) {
            std::string root_rel = "/" + NormalizeSlashes(rel_to_root.generic_string());
            result += prefix + root_rel + suffix;
        } else {
            fs::path src_parent = resolved.parent_path();
            std::string parent_key = src_parent.generic_string();
            fs::path dest_dir;
            auto cit = staged_dirs_cache.find(parent_key);
            if (cit != staged_dirs_cache.end()) {
                dest_dir = cit->second;
            } else {
                size_t idx = staged_dirs_cache.size() + 1;
                dest_dir = stage_dir / ("ext_" + std::to_string(idx));
                fs::create_directories(dest_dir, ec);
                for (const auto& entry : fs::directory_iterator(src_parent, ec)) {
                    if (!entry.is_regular_file(ec)) continue;
                    auto ext = entry.path().extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
                        return static_cast<char>(std::tolower(c));
                    });
                    if (entry.path() == resolved || ext == ".typ" || ext == ".bib" || ext == ".yml" ||
                        ext == ".yaml" || ext == ".json" || ext == ".toml" || ext == ".svg" || ext == ".png" || ext == ".jpg") {
                        fs::copy_file(entry.path(), dest_dir / entry.path().filename(),
                                      fs::copy_options::overwrite_existing, ec);
                    }
                }
                staged_dirs_cache.emplace(parent_key, dest_dir);
            }
            fs::path staged_file = dest_dir / resolved.filename();
            fs::path rel_staged = fs::relative(staged_file, norm_root, ec);
            std::string root_rel = "/" + NormalizeSlashes(rel_staged.generic_string());
            result += prefix + root_rel + suffix;
        }
    }

    result.append(source, last_pos, source.size() - last_pos);
    return result;
}

std::string ExtractHtmlBodyInner(const std::string& html) {
    size_t bopen = html.find("<body");
    if (bopen == std::string::npos) return html;
    size_t gt = html.find('>', bopen);
    if (gt == std::string::npos) return html;
    size_t bclose = html.rfind("</body>");
    if (bclose == std::string::npos || bclose <= gt) return html.substr(gt + 1);
    return html.substr(gt + 1, bclose - (gt + 1));
}

struct MathSpan {
    size_t start = 0;
    size_t end   = 0;
    bool   is_block = false;
};

std::vector<MathSpan> FindTopLevelMathElements(const std::string& body) {
    std::vector<MathSpan> spans;
    size_t pos = 0;
    while ((pos = body.find("<math", pos)) != std::string::npos) {
        size_t after_tag = pos + 5;
        if (after_tag < body.size() && body[after_tag] != '>' && !std::isspace(static_cast<unsigned char>(body[after_tag]))) {
            pos = after_tag;
            continue;
        }
        size_t open_end = body.find('>', pos);
        if (open_end == std::string::npos) break;
        std::string_view open_tag(body.data() + pos, open_end - pos + 1);
        bool is_block = (open_tag.find("display=\"block\"") != std::string_view::npos ||
                         open_tag.find("display='block'") != std::string_view::npos);

        size_t close_pos = body.find("</math>", open_end + 1);
        if (close_pos == std::string::npos) break;
        spans.push_back({ pos, close_pos + 7, is_block });
        pos = close_pos + 7;
    }
    return spans;
}

std::vector<std::pair<int, fs::path>> CollectNumberedPngs(const fs::path& dir, const std::string& prefix) {
    std::vector<std::pair<int, fs::path>> pages;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string name = entry.path().filename().string();
        if (name.rfind(prefix, 0) == 0 && entry.path().extension() == ".png") {
            std::string num_s = name.substr(prefix.size(), name.size() - prefix.size() - 4);
            int idx = 0;
            try { idx = std::stoi(num_s); } catch (...) { idx = 0; }
            if (idx > 0) pages.emplace_back(idx, entry.path());
        }
    }
    std::sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return pages;
}

using AssetTuple = std::tuple<std::string, std::string, std::string, std::vector<uint8_t>>;

bm_compiled_markdown_t* BuildCompiledResult(
    const std::string& html,
    const std::string& plain,
    const std::vector<AssetTuple>& assets
) {
    auto* out = new (std::nothrow) bm_compiled_markdown_t{};
    if (!out) return nullptr;
    out->html       = dup_cstr(html);
    out->plain_text = dup_cstr(plain);
    out->inline_asset_count = assets.size();
    if (!assets.empty()) {
        out->inline_assets = new (std::nothrow) bm_inline_asset_t[assets.size()]();
        if (!out->inline_assets) {
            bm_compiled_markdown_free(out);
            return nullptr;
        }
        for (size_t i = 0; i < assets.size(); ++i) {
            const auto& [cid, fname, mime, data] = assets[i];
            out->inline_assets[i].content_id = dup_cstr(cid);
            out->inline_assets[i].filename   = dup_cstr(fname);
            out->inline_assets[i].mime_type  = dup_cstr(mime);
            out->inline_assets[i].data_len   = data.size();
            if (!data.empty()) {
                out->inline_assets[i].data = new (std::nothrow) uint8_t[data.size()];
                if (out->inline_assets[i].data) {
                    std::memcpy(out->inline_assets[i].data, data.data(), data.size());
                }
            }
        }
    }
    return out;
}

std::string WrapEmailSafeHtml(const std::string& body_inner, bool dark) {
    const char* bg     = dark ? "#1e1e1e" : "#ffffff";
    const char* fg     = dark ? "#e6e6e6" : "#1f2328";
    const char* border = dark ? "#30363d" : "#d0d7de";
    const char* codebg = dark ? "#2d333b" : "#f6f8fa";
    const char* link   = dark ? "#58a6ff" : "#0969da";
    std::ostringstream oss;
    oss << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>"
        << "body{margin:0;padding:12px;background:" << bg << ";color:" << fg
        << ";font-family:-apple-system,BlinkMacSystemFont,'Segoe UI','Noto Sans','Microsoft YaHei',sans-serif;"
        << "font-size:14.5px;line-height:1.65;word-wrap:break-word;}"
        << "h1,h2,h3,h4{margin:14px 0 8px 0;font-weight:600;line-height:1.3;}"
        << "h1{font-size:21px;padding-bottom:6px;border-bottom:1px solid " << border << ";}"
        << "h2{font-size:18px;padding-bottom:5px;border-bottom:1px solid " << border << ";}"
        << "h3{font-size:16px;}p{margin:0 0 10px 0;}a{color:" << link << ";text-decoration:none;}"
        << "ul,ol{margin:8px 0;padding-left:22px;}li{margin:4px 0;}"
        << "table{border-collapse:collapse;margin:12px 0;font-size:13.5px;}"
        << "th,td{border:1px solid " << border << ";padding:7px 12px;}"
        << "th{background:" << codebg << ";font-weight:600;}"
        << "pre{margin:12px 0;padding:12px 14px;background:" << codebg << ";border:1px solid " << border
        << ";border-radius:6px;overflow-x:auto;font-family:Consolas,Menlo,monospace;font-size:13px;}"
        << "code{background:" << codebg << ";padding:1px 5px;border-radius:4px;font-family:Consolas,Menlo,monospace;font-size:0.9em;}"
        << "pre code{background:transparent;padding:0;}"
        << "blockquote{margin:10px 0;padding:8px 14px;border-left:4px solid " << border << ";background:" << codebg << ";}"
        << "</style></head><body style=\"margin:0;padding:12px;background:" << bg << ";color:" << fg
        << ";font-family:-apple-system,'Segoe UI','Noto Sans','Microsoft YaHei',sans-serif;font-size:14.5px;line-height:1.65;\">"
        << body_inner << "</body></html>";
    return oss.str();
}

} // namespace
} // namespace bm

extern "C" {

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_typst_find_binary(
    const char*  override_bin,
    char**       out_path,
    bm_error_t** out_error
) {
    bm::clear_out_error(out_error);
    if (!out_path) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_path is required"));
    }
    *out_path = nullptr;
    std::string resolved;
    if (bm::FindTypstBinaryResolved(override_bin, resolved)) {
        *out_path = bm::dup_cstr(resolved);
        return BM_OK;
    }
    return bm::set_out_error(out_error, bm::Error::make(
        BM_ERR_NOT_FOUND,
        "Typst CLI binary not found in PATH or ./Tools/typst/*"
    ));
}

BURNMAIL_API bool BURNMAIL_CALL bm_typst_is_available(const char* typst_binary) {
    std::string bin = bm::FindTypstBinary(typst_binary);
    auto r = bm::RunProcess(bin, { "--version" }, 4000);
    return r.launched && r.exit_code == 0;
}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_typst_compile(
    const char*                typst_utf8,
    size_t                     typst_len,
    const bm_typst_options_t*  options,
    bm_compiled_markdown_t**   out_result,
    bm_error_t**               out_error
) {
    bm::clear_out_error(out_error);
    if (!out_result) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_result must not be NULL"));
    }
    *out_result = nullptr;

    if (options && options->struct_size != sizeof(bm_typst_options_t)) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid bm_typst_options_t struct_size"));
    }

    std::string src;
    if (typst_utf8) {
        src = (typst_len > 0) ? std::string(typst_utf8, typst_len) : std::string(typst_utf8);
    }

    uint32_t flags = options ? options->flags : BM_TYPST_DEFAULT;
    bool allow_external = (flags & BM_TYPST_RESTRICT_WORKSPACE) == 0;
    bool dark_theme     = (flags & BM_TYPST_DARK_THEME) != 0;
    bool force_png      = (flags & BM_TYPST_FORCE_PNG) != 0;
    float ppi           = (options && options->ppi > 36.0f) ? options->ppi : 192.0f; // 192 PPI = exact 2x CSS 96 DPI
    int32_t timeout_ms  = (options && options->timeout_ms > 0) ? options->timeout_ms : 15000;
    std::string bin     = bm::FindTypstBinary(options ? options->typst_binary : nullptr);

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path working_dir = (options && options->working_dir && options->working_dir[0])
                           ? fs::path(options->working_dir)
                           : fs::current_path(ec);

    std::vector<fs::path> search_paths;
    if (options && options->template_search_paths) {
        for (size_t i = 0; i < options->template_search_path_count; ++i) {
            if (options->template_search_paths[i] && options->template_search_paths[i][0]) {
                search_paths.emplace_back(options->template_search_paths[i]);
            }
        }
    }

    uint64_t seq = bm::g_temp_seq.fetch_add(1, std::memory_order_relaxed);
    auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path tmp_base = fs::temp_directory_path(ec);
    if (ec || tmp_base.empty()) tmp_base = working_dir;
    fs::path job_dir = tmp_base / ("burnmail_typst_" + std::to_string(stamp) + "_" + std::to_string(seq));
    fs::create_directories(job_dir, ec);

    struct DirGuard {
        fs::path dir;
        ~DirGuard() {
            std::error_code e;
            fs::remove_all(dir, e);
        }
    } cleanup{ job_dir };

    fs::path compile_root;
    if (options && options->root_dir && options->root_dir[0]) {
        compile_root = fs::path(options->root_dir);
    } else if (allow_external) {
#if defined(_WIN32)
        fs::path abs_job = fs::weakly_canonical(job_dir, ec);
        if (ec) abs_job = job_dir;
        compile_root = abs_job.root_path();
#else
        compile_root = "/";
#endif
    } else {
        compile_root = working_dir.empty() ? job_dir : working_dir;
    }

    fs::path stage_dir = job_dir / "_ext_templates";
    std::unordered_map<std::string, fs::path> staged_cache;

    std::string rewritten = bm::ResolveCrossWorkspaceImports(
        src, working_dir, search_paths, compile_root, stage_dir, allow_external, staged_cache
    );

    fs::path draft_path = job_dir / "draft.typ";
    {
        std::ofstream ofs(draft_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Failed to write temporary Typst file"));
        }
        ofs.write(rewritten.data(), static_cast<std::streamsize>(rewritten.size()));
    }

    // 1. DEFAULT PATH: HTML-first (`--features html --format html`) for prose/headings/links/lists/tables,
    //    converting ONLY math equations (<math>...</math>) into tight 2x HiDPI inline PNGs via Typst itself!
    if (!force_png) {
        fs::path html_out = job_dir / "draft.html";
        std::vector<std::string> html_args = {
            "compile",
            "--features", "html",
            "--format", "html",
            "--root", compile_root.string(),
            draft_path.string(),
            html_out.string()
        };
        auto html_proc = bm::RunProcess(bin, html_args, timeout_ms);
        if (!html_proc.launched) {
            return bm::set_out_error(out_error, bm::Error::make(
                BM_ERR_NOT_FOUND,
                "Typst CLI binary not found. Please install typst (https://typst.app) and ensure it is in PATH."
            ));
        }

        if (html_proc.exit_code == 0 && fs::exists(html_out, ec)) {
            std::vector<uint8_t> html_bytes;
            if (bm::ReadFileBytes(html_out, html_bytes)) {
                std::string raw_html(reinterpret_cast<const char*>(html_bytes.data()), html_bytes.size());
                std::string body_inner = bm::ExtractHtmlBodyInner(raw_html);
                auto math_spans = bm::FindTopLevelMathElements(body_inner);

                std::vector<bm::AssetTuple> assets;
                if (!math_spans.empty()) {
                    // Render ONLY the math equations onto tight transparent auto-sized pages using Typst's own math engine!
                    fs::path eq_src_path = job_dir / "_bm_eq_extract.typ";
                    const char* ink = dark_theme ? "#f1f1f1" : "#1e1e1e";
                    {
                        std::ofstream efs(eq_src_path, std::ios::binary | std::ios::trunc);
                        efs << "#let _bm_eqs = state(\"_bm_eqs\", ())\n"
                            << "#{\n"
                            << "  show math.equation: it => {\n"
                            << "    _bm_eqs.update(arr => arr + (it,))\n"
                            << "    it\n"
                            << "  }\n"
                            << "  hide[ #include \"draft.typ\" ]\n"
                            << "}\n"
                            << "#set text(size: 11.5pt, fill: rgb(\"" << ink << "\"))\n"
                            << "#context {\n"
                            << "  for eq in _bm_eqs.final() {\n"
                            << "    page(width: auto, height: auto, margin: 3pt, fill: none)[#eq]\n"
                            << "  }\n"
                            << "}\n";
                    }

                    fs::path eq_png_pattern = job_dir / "eq-{n}.png";
                    char ppi_buf[32]{};
                    std::snprintf(ppi_buf, sizeof(ppi_buf), "%.1f", ppi);
                    std::vector<std::string> eq_args = {
                        "compile",
                        "--format", "png",
                        "--ppi", ppi_buf,
                        "--root", compile_root.string(),
                        eq_src_path.string(),
                        eq_png_pattern.string()
                    };
                    auto eq_proc = bm::RunProcess(bin, eq_args, timeout_ms);
                    if (eq_proc.launched && eq_proc.exit_code == 0) {
                        auto eq_pages = bm::CollectNumberedPngs(job_dir, "eq-");
                        if (eq_pages.size() >= math_spans.size()) {
                            // The trailing math_spans.size() pages correspond 1-to-1 with math_spans in document order!
                            size_t page_offset = eq_pages.size() - math_spans.size();
                            double scale = std::max(1.0, static_cast<double>(ppi) / 96.0);

                            std::string replaced;
                            replaced.reserve(body_inner.size() + math_spans.size() * 160);
                            size_t cursor = 0;

                            for (size_t i = 0; i < math_spans.size(); ++i) {
                                const auto& sp = math_spans[i];
                                replaced.append(body_inner, cursor, sp.start - cursor);
                                cursor = sp.end;

                                std::vector<uint8_t> png_bytes;
                                if (!bm::ReadFileBytes(eq_pages[page_offset + i].second, png_bytes) || png_bytes.empty()) {
                                    replaced.append(body_inner, sp.start, sp.end - sp.start);
                                    continue;
                                }

                                uint32_t pw = 0, ph = 0;
                                bm::ParsePngDimensions(png_bytes, pw, ph);
                                int log_w = pw > 0 ? static_cast<int>(std::lround(static_cast<double>(pw) / scale)) : 48;
                                int log_h = ph > 0 ? static_cast<int>(std::lround(static_cast<double>(ph) / scale)) : 20;

                                std::string cid   = "typst-math-" + std::to_string(i + 1) + "@burnmail";
                                std::string fname = "typst-math-" + std::to_string(i + 1) + ".png";
                                assets.emplace_back(cid, fname, "image/png", std::move(png_bytes));

                                char dim_buf[160]{};
                                std::snprintf(dim_buf, sizeof(dim_buf),
                                    " width=\"%d\" height=\"%d\" style=\"width:%dpx;height:%dpx;vertical-align:middle;max-width:100%%;\"",
                                    log_w, log_h, log_w, log_h);

                                if (sp.is_block) {
                                    if (dark_theme) {
                                        replaced += "<div style=\"text-align:center;margin:12px 0;padding:10px 14px;background:#25282e;border:1px solid #30363d;border-radius:6px;\">"
                                                    "<img src=\"cid:" + cid + "\" alt=\"math\"" + dim_buf + "/></div>";
                                    } else {
                                        // White matte keeps dark formula ink crisp even when recipient forces Dark Mode!
                                        replaced += "<div style=\"text-align:center;margin:12px 0;\">"
                                                    "<span style=\"display:inline-block;background:#ffffff;border:1px solid #d0d7de;padding:8px 14px;border-radius:6px;\">"
                                                    "<img src=\"cid:" + cid + "\" alt=\"math\"" + dim_buf + "/></span></div>";
                                    }
                                } else {
                                    if (dark_theme) {
                                        replaced += "<img src=\"cid:" + cid + "\" alt=\"math\"" + dim_buf + "/>";
                                    } else {
                                        // Protective white pill matte so dark-mode email clients never turn black ink invisible!
                                        replaced += "<span style=\"display:inline-block;background:#ffffff;padding:1px 4px;border-radius:3px;vertical-align:middle;\">"
                                                    "<img src=\"cid:" + cid + "\" alt=\"math\"" + dim_buf + "/></span>";
                                    }
                                }
                            }
                            replaced.append(body_inner, cursor, body_inner.size() - cursor);
                            body_inner = std::move(replaced);
                        }
                    }
                }

                std::string final_html = bm::WrapEmailSafeHtml(body_inner, dark_theme);
                auto* compiled = bm::BuildCompiledResult(final_html, src, assets);
                if (!compiled) {
                    return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
                }
                *out_result = compiled;
                return BM_OK;
            }
        }
        // If HTML export failed (e.g. user used strictly paged-only layout features), fall through to PNG fallback!
    }

    // 2. FALLBACK / EXPLICIT FULL-PAGE PNG PATH (`BM_TYPST_FORCE_PNG` or paged-only Typst document)
    std::string full_paged_src = bm::HasUserPageSetup(rewritten)
                                 ? rewritten
                                 : (bm::MakePagedPreamble(dark_theme) + rewritten);
    fs::path paged_input = job_dir / "draft_paged.typ";
    {
        std::ofstream ofs(paged_input, std::ios::binary | std::ios::trunc);
        ofs.write(full_paged_src.data(), static_cast<std::streamsize>(full_paged_src.size()));
    }

    fs::path png_pattern = job_dir / "page-{n}.png";
    char ppi_buf[32]{};
    std::snprintf(ppi_buf, sizeof(ppi_buf), "%.1f", ppi);
    std::vector<std::string> args = {
        "compile",
        "--format", "png",
        "--ppi", ppi_buf,
        "--root", compile_root.string(),
        paged_input.string(),
        png_pattern.string()
    };

    auto proc = bm::RunProcess(bin, args, timeout_ms);
    if (!proc.launched) {
        return bm::set_out_error(out_error, bm::Error::make(
            BM_ERR_NOT_FOUND,
            "Typst CLI binary not found. Please install typst (https://typst.app) and ensure it is in PATH."
        ));
    }
    if (proc.exit_code != 0) {
        std::string msg = "Typst compile failed";
        if (!proc.stderr_str.empty()) { msg += ": "; msg += proc.stderr_str; }
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, msg));
    }

    auto pages = bm::CollectNumberedPngs(job_dir, "page-");
    if (pages.empty()) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Typst produced no PNG pages"));
    }

    std::vector<bm::AssetTuple> assets;
    std::ostringstream html;
    double scale = std::max(1.0, static_cast<double>(ppi) / 96.0);

    for (size_t i = 0; i < pages.size(); ++i) {
        std::vector<uint8_t> bytes;
        if (!bm::ReadFileBytes(pages[i].second, bytes) || bytes.empty()) continue;

        uint32_t pw = 0, ph = 0;
        bm::ParsePngDimensions(bytes, pw, ph);
        int log_w = pw > 0 ? static_cast<int>(std::lround(static_cast<double>(pw) / scale)) : 620;
        int log_h = ph > 0 ? static_cast<int>(std::lround(static_cast<double>(ph) / scale)) : 200;

        std::string cid   = "typst-page-" + std::to_string(i + 1) + "@burnmail";
        std::string fname = "typst-page-" + std::to_string(i + 1) + ".png";
        assets.emplace_back(cid, fname, "image/png", std::move(bytes));

        html << "<div style=\"text-align:center;margin:0 0 10px 0;\">"
             << "<img src=\"cid:" << cid << "\" width=\"" << log_w << "\" height=\"" << log_h
             << "\" style=\"width:" << log_w << "px;height:" << log_h << "px;max-width:100%;display:inline-block;\"/>"
             << "</div>";
    }

    auto* compiled = bm::BuildCompiledResult(bm::WrapEmailSafeHtml(html.str(), dark_theme), src, assets);
    if (!compiled) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
    }
    *out_result = compiled;
    return BM_OK;
}

} // extern "C"
