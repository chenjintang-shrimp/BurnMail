#pragma once

#include <burnmail/lsp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace BurnMail::UiCommon {

struct LspDiagItem {
    int32_t     start_line = 0; // 0-based
    int32_t     start_col  = 0;
    int32_t     end_line   = 0;
    int32_t     end_col    = 0;
    int32_t     severity   = 2; // 1=Error, 2=Warning, 3=Info, 4=Hint
    std::string message;
    std::string code;
};

struct LspCompletionItem {
    std::string label;
    std::string insert_text;
    std::string detail;
    int32_t     kind = 0;
};

struct LspSnapshot {
    std::string              server_name; // e.g. "tinymist", "marksman", "built-in"
    std::string              server_path; // Resolved binary path when external_live == true
    bool                     external_live = false;
    std::vector<LspDiagItem> diagnostics;
};

// Compute 0-based (line, UTF-16 column) from a UTF-8 string and UTF-8 byte offset.
inline void Utf8OffsetToLineCol(const std::string& text, size_t byte_offset, int32_t& out_line, int32_t& out_col) {
    size_t lim = std::min(byte_offset, text.size());
    int32_t line = 0;
    int32_t col  = 0;
    for (size_t i = 0; i < lim; ) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\n') {
            ++line;
            col = 0;
            ++i;
        } else if (c == '\r') {
            ++i;
        } else if ((c & 0x80u) == 0) {
            ++col;
            ++i;
        } else if ((c & 0xE0u) == 0xC0u) {
            ++col;
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u) {
            ++col;
            i += 3;
        } else if ((c & 0xF8u) == 0xF0u) {
            col += 2; // UTF-16 surrogate pair
            i += 4;
        } else {
            ++i;
        }
    }
    out_line = line;
    out_col  = col;
}

// Extract the prefix token immediately before cursor (e.g. "#imp", "\fra", "[!TI")
inline std::string ExtractTokenPrefix(const std::string& text, size_t byte_offset, size_t* out_token_start = nullptr) {
    size_t pos = std::min(byte_offset, text.size());
    size_t start = pos;
    while (start > 0) {
        unsigned char c = static_cast<unsigned char>(text[start - 1]);
        if (std::isalnum(c) || c == '_' || c == '-' || c == '#' || c == '\\' || c == '[' || c == '!' || c == '.') {
            --start;
            if (c == '#' || c == '\\' || c == '[') break;
        } else {
            break;
        }
    }
    if (out_token_start) *out_token_start = start;
    return text.substr(start, pos - start);
}

// Thread-safe shared LSP controller for all BurnMail native UI compose editors.
// Connects to real `tinymist` (Typst) / `marksman` / `markdown-oxide` (Markdown) via burnmail_core's
// bm_lsp_* C ABI when available, and gracefully falls back to fast built-in completions & syntax checks.
class EditorLspController {
public:
    EditorLspController() = default;
    ~EditorLspController() { Stop(); }

    EditorLspController(const EditorLspController&) = delete;
    EditorLspController& operator=(const EditorLspController&) = delete;

    // Configure explicit binary path (or directory) for a language server (e.g. "tinymist" -> "D:/Tools/tinymist.exe")
    // and force the next sync/completion to reconnect with the new path.
    void SetCustomServerPath(const std::string& server_name, const std::string& path) {
        bm_error_t* err = nullptr;
        bm_lsp_set_server_path(server_name.c_str(), path.empty() ? nullptr : path.c_str(), &err);
        bm_error_free(err);
        std::lock_guard<std::mutex> lk(mu_);
        StopLocked();
        tried_start_ = false;
    }

    void AddSearchDir(const std::string& dir_path) {
        bm_error_t* err = nullptr;
        bm_lsp_add_search_dir(dir_path.c_str(), &err);
        bm_error_free(err);
        std::lock_guard<std::mutex> lk(mu_);
        if (!session_) tried_start_ = false;
    }

    std::string ResolvedServerPath() const {
        std::lock_guard<std::mutex> lk(mu_);
        return server_path_;
    }

    // Ensure LSP session matches language ("typst" or "markdown"). Non-blocking safe to call from worker or UI.
    void EnsureLanguage(const std::string& language_id, const std::string& initial_text = {}) {
        std::lock_guard<std::mutex> lk(mu_);
        if (language_id == active_lang_ && (session_ != nullptr || tried_start_)) {
            return;
        }
        StopLocked();
        active_lang_ = language_id;
        tried_start_ = true;
        doc_version_ = 1;
        doc_opened_  = false;
        server_name_ = "built-in";
        server_path_.clear();

        std::string bin_path;
        std::vector<const char*> args;
        std::string srv_label;
        const char* init_json = nullptr;

        auto try_find = [&](const char* exe) -> bool {
            char* found = nullptr;
            bm_error_t* err = nullptr;
            bool ok = (bm_lsp_find_server(exe, &found, &err) == BM_OK && found && found[0]);
            if (ok) bin_path = found;
            bm_string_free(found);
            bm_error_free(err);
            return ok;
        };

        if (language_id == "typst") {
            if (try_find("tinymist")) {
                srv_label = "tinymist";
                args = { "lsp" };
                init_json = "{\"exportPdf\":\"never\"}";
            }
        } else if (language_id == "markdown") {
            if (try_find("marksman")) {
                srv_label = "marksman";
                args = { "server" };
            } else if (try_find("markdown-oxide")) {
                srv_label = "markdown-oxide";
            }
        }

        if (bin_path.empty()) {
            return;
        }

        std::error_code ec;
        std::filesystem::path cwd = std::filesystem::current_path(ec);
        std::string ws_root = cwd.empty() ? "" : cwd.string();

        bm_lsp_options_t opts{};
        opts.struct_size       = sizeof(opts);
        opts.command           = bin_path.c_str();
        opts.args              = args.empty() ? nullptr : args.data();
        opts.arg_count         = args.size();
        opts.workspace_root    = ws_root.empty() ? nullptr : ws_root.c_str();
        opts.init_options_json = init_json;
        opts.init_timeout_ms   = 4000;

        bm_error_t* err = nullptr;
        if (bm_lsp_session_start(&opts, &session_, &err) == BM_OK && session_) {
            server_name_ = srv_label;
            server_path_ = bin_path;
            std::filesystem::path draft = (cwd.empty() ? std::filesystem::temp_directory_path(ec) : cwd) /
                                          (language_id == "typst" ? "burnmail_draft.typ" : "burnmail_draft.md");
            std::string path_str = draft.generic_string();
            if (!path_str.empty() && path_str[0] != '/') {
                doc_uri_ = "file:///" + path_str;
            } else {
                doc_uri_ = "file://" + path_str;
            }
            bm_error_t* oerr = nullptr;
            if (bm_lsp_did_open(session_, doc_uri_.c_str(), language_id.c_str(), doc_version_, initial_text.c_str(), &oerr) == BM_OK) {
                doc_opened_ = true;
            }
            bm_error_free(oerr);
        }
        bm_error_free(err);
    }

    void Stop() {
        std::lock_guard<std::mutex> lk(mu_);
        StopLocked();
    }

    // Sync updated text and return fresh diagnostics snapshot (call from background thread for zero UI jank).
    LspSnapshot SyncAndDiagnose(const std::string& language_id, const std::string& full_text) {
        EnsureLanguage(language_id, full_text);

        LspSnapshot snap;
        std::lock_guard<std::mutex> lk(mu_);
        snap.server_name   = server_name_;
        snap.server_path   = server_path_;
        snap.external_live = (session_ != nullptr && bm_lsp_session_is_alive(session_));

        if (snap.external_live && doc_opened_) {
            ++doc_version_;
            bm_error_t* err = nullptr;
            bm_lsp_did_change(session_, doc_uri_.c_str(), doc_version_, full_text.c_str(), &err);
            bm_error_free(err);

            // Brief yield so fast LSPs like tinymist can publish fresh diagnostics
            std::this_thread::sleep_for(std::chrono::milliseconds(60));

            bm_lsp_diagnostic_list_t* dlist = nullptr;
            if (bm_lsp_poll_diagnostics(session_, doc_uri_.c_str(), &dlist, &err) == BM_OK && dlist) {
                snap.diagnostics.reserve(dlist->count);
                for (size_t i = 0; i < dlist->count; ++i) {
                    const auto& d = dlist->items[i];
                    snap.diagnostics.push_back({
                        d.start_line, d.start_col, d.end_line, d.end_col, d.severity,
                        d.message ? d.message : "",
                        d.code ? d.code : ""
                    });
                }
                bm_lsp_diagnostic_list_free(dlist);
            }
            bm_error_free(err);
        } else {
            snap.diagnostics = RunBuiltinDiagnostics(language_id, full_text);
        }
        return snap;
    }

    // Request completions at 0-based (line, col). Falls back to built-in snippet completions when offline.
    std::vector<LspCompletionItem> Complete(
        const std::string& language_id,
        const std::string& full_text,
        size_t cursor_byte_offset
    ) {
        EnsureLanguage(language_id, full_text);

        int32_t line = 0, col = 0;
        Utf8OffsetToLineCol(full_text, cursor_byte_offset, line, col);
        std::string prefix = ExtractTokenPrefix(full_text, cursor_byte_offset);

        std::vector<LspCompletionItem> items;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (session_ && bm_lsp_session_is_alive(session_) && doc_opened_) {
                ++doc_version_;
                bm_error_t* err = nullptr;
                bm_lsp_did_change(session_, doc_uri_.c_str(), doc_version_, full_text.c_str(), &err);
                bm_error_free(err); err = nullptr;

                bm_lsp_completion_list_t* clist = nullptr;
                if (bm_lsp_complete(session_, doc_uri_.c_str(), line, col, 1500, &clist, &err) == BM_OK && clist) {
                    size_t limit = std::min<size_t>(clist->count, 24);
                    items.reserve(limit);
                    for (size_t i = 0; i < limit; ++i) {
                        const auto& it = clist->items[i];
                        std::string lbl = it.label ? it.label : "";
                        std::string ins = (it.insert_text && it.insert_text[0]) ? it.insert_text : lbl;
                        if (!lbl.empty()) {
                            items.push_back({ std::move(lbl), std::move(ins), it.detail ? it.detail : "", it.kind });
                        }
                    }
                    bm_lsp_completion_list_free(clist);
                }
                bm_error_free(err);
            }
        }

        if (items.empty()) {
            items = RunBuiltinCompletions(language_id, prefix);
        }
        return items;
    }

    // Request hover documentation at cursor.
    std::string Hover(const std::string& language_id, const std::string& full_text, size_t cursor_byte_offset) {
        EnsureLanguage(language_id, full_text);
        int32_t line = 0, col = 0;
        Utf8OffsetToLineCol(full_text, cursor_byte_offset, line, col);

        std::lock_guard<std::mutex> lk(mu_);
        if (!session_ || !bm_lsp_session_is_alive(session_) || !doc_opened_) return {};
        bm_lsp_hover_t* hover = nullptr;
        bm_error_t* err = nullptr;
        std::string out;
        if (bm_lsp_hover(session_, doc_uri_.c_str(), line, col, 1200, &hover, &err) == BM_OK && hover && hover->contents) {
            out = hover->contents;
        }
        bm_lsp_hover_free(hover);
        bm_error_free(err);
        return out;
    }

    static std::string FormatStatusLine(const LspSnapshot& snap) {
        size_t errs = 0, warns = 0;
        for (const auto& d : snap.diagnostics) {
            if (d.severity == 1) ++errs;
            else if (d.severity == 2) ++warns;
        }
        std::string s = "LSP (" + (snap.server_name.empty() ? std::string("built-in") : snap.server_name) + ")";
        if (errs == 0 && warns == 0) {
            s += " · OK · Ctrl+Space complete";
        } else {
            s += " · ";
            if (errs > 0) s += std::to_string(errs) + (errs == 1 ? " error" : " errors");
            if (errs > 0 && warns > 0) s += ", ";
            if (warns > 0) s += std::to_string(warns) + (warns == 1 ? " warning" : " warnings");
            if (!snap.diagnostics.empty()) {
                s += " — L" + std::to_string(snap.diagnostics[0].start_line + 1) + ": " + snap.diagnostics[0].message;
            }
        }
        return s;
    }

private:
    void StopLocked() {
        if (session_) {
            if (doc_opened_) {
                bm_error_t* err = nullptr;
                bm_lsp_did_close(session_, doc_uri_.c_str(), &err);
                bm_error_free(err);
            }
            bm_lsp_session_stop(session_);
            session_ = nullptr;
        }
        doc_opened_  = false;
        tried_start_ = false;
        active_lang_.clear();
        server_name_ = "built-in";
    }

    static std::vector<LspDiagItem> RunBuiltinDiagnostics(const std::string& lang, const std::string& text) {
        std::vector<LspDiagItem> out;
        int32_t line = 0;
        int fence_open_line = -1;
        int dollar_count = 0;
        int last_dollar_line = 0;
        int brace_depth = 0;
        int last_brace_line = 0;
        bool in_code_fence = false;

        size_t pos = 0;
        while (pos <= text.size()) {
            size_t nl = text.find('\n', pos);
            std::string_view lv = (nl == std::string::npos)
                                  ? std::string_view(text).substr(pos)
                                  : std::string_view(text).substr(pos, nl - pos);
            if (!lv.empty() && lv.back() == '\r') lv.remove_suffix(1);

            if (lv.rfind("```", 0) == 0) {
                in_code_fence = !in_code_fence;
                fence_open_line = in_code_fence ? line : -1;
            } else if (!in_code_fence) {
                for (size_t i = 0; i < lv.size(); ++i) {
                    char c = lv[i];
                    if (c == '\\' && i + 1 < lv.size()) { ++i; continue; }
                    if (c == '$') {
                        if (i + 1 < lv.size() && lv[i + 1] == '$') ++i;
                        ++dollar_count;
                        last_dollar_line = line;
                    } else if (lang == "typst") {
                        if (c == '{') { ++brace_depth; last_brace_line = line; }
                        else if (c == '}') { --brace_depth; }
                    }
                }
            }

            if (nl == std::string::npos) break;
            pos = nl + 1;
            ++line;
        }

        if (in_code_fence && fence_open_line >= 0) {
            out.push_back({ fence_open_line, 0, fence_open_line, 3, 1, "Unclosed fenced code block (```)", "BM001" });
        }
        if ((dollar_count % 2) != 0) {
            out.push_back({ last_dollar_line, 0, last_dollar_line, 1, 2, "Unclosed math delimiter ($)", "BM002" });
        }
        if (lang == "typst" && brace_depth != 0) {
            out.push_back({ last_brace_line, 0, last_brace_line, 1, 1, "Mismatched '{' / '}' braces in Typst block", "BM003" });
        }
        return out;
    }

    static std::vector<LspCompletionItem> RunBuiltinCompletions(const std::string& lang, const std::string& prefix) {
        static const std::vector<LspCompletionItem> kTypstItems = {
            { "#import",  "#import \"../templates/letter.typ\": *", "Import cross-workspace Typst template", 9 },
            { "#include", "#include \"../templates/body.typ\"",     "Include external Typst file", 9 },
            { "#set",     "#set text(size: 11pt)",                  "Typst set rule", 14 },
            { "#show",    "#show heading: it => strong(it)",        "Typst show rule", 14 },
            { "#let",     "#let name = ",                           "Define variable or function", 14 },
            { "#link",    "#link(\"https://\")[Label]",             "Hyperlink", 3 },
            { "#table",   "#table(columns: 2, [A], [B])",           "Table layout", 3 },
            { "#align",   "#align(center)[]",                       "Align block", 3 },
            { "#figure",  "#figure([], caption: [])",               "Figure with caption", 3 },
            { "sum",      "sum_(k=1)^oo ",                          "Summation operator", 15 },
            { "frac",     "a/b",                                    "Fraction", 15 },
            { "sqrt",     "sqrt(a^2 + b^2)",                        "Square root", 15 },
            { "quad",     "quad ",                                  "Math quad space", 15 },
        };
        static const std::vector<LspCompletionItem> kMdItems = {
            { "[!NOTE]",      "> [!NOTE]\n> ",      "GitHub Note callout", 15 },
            { "[!TIP]",       "> [!TIP]\n> ",       "GitHub Tip callout", 15 },
            { "[!IMPORTANT]", "> [!IMPORTANT]\n> ", "GitHub Important callout", 15 },
            { "[!WARNING]",   "> [!WARNING]\n> ",   "GitHub Warning callout", 15 },
            { "[!CAUTION]",   "> [!CAUTION]\n> ",   "GitHub Caution callout", 15 },
            { "\\frac",       "\\frac{a}{b}",       "LaTeX fraction (2x PNG)", 15 },
            { "\\sqrt",       "\\sqrt{a^2 + b^2}",  "LaTeX square root (2x PNG)", 15 },
            { "\\sum",        "\\sum_{k=1}^{\\infty} ", "LaTeX summation", 15 },
            { "\\int",        "\\int_{0}^{\\infty} ",   "LaTeX integral", 15 },
            { "\\alpha",      "\\alpha",            "Greek alpha", 15 },
            { "\\pi",         "\\pi",               "Greek pi", 15 },
            { "table",        "| Col 1 | Col 2 |\n| :--- | :--- |\n| A | B |\n", "GFM Table", 15 },
            { "code",         "```cpp\n\n```\n",    "Fenced code block", 15 },
        };

        const auto& pool = (lang == "typst") ? kTypstItems : kMdItems;
        std::string low_p = prefix;
        std::transform(low_p.begin(), low_p.end(), low_p.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });

        std::vector<LspCompletionItem> out;
        for (const auto& item : pool) {
            if (low_p.empty()) {
                out.push_back(item);
                continue;
            }
            std::string low_l = item.label;
            std::transform(low_l.begin(), low_l.end(), low_l.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (low_l.find(low_p) != std::string::npos) {
                out.push_back(item);
            }
        }
        return out.empty() ? pool : out;
    }

    mutable std::mutex mu_;
    bm_lsp_session_t*  session_ = nullptr;
    std::string        active_lang_;
    std::string        doc_uri_;
    std::string        server_name_ = "built-in";
    std::string        server_path_;
    int32_t            doc_version_ = 1;
    bool               doc_opened_  = false;
    bool               tried_start_ = false;
};

} // namespace BurnMail::UiCommon
