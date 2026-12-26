#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace BurnMail::Uri {

inline constexpr const char* kScheme = "burnmail";
inline constexpr int kExportVersion  = 1;

struct ExportedSettings {
    bool        present              = false;
    std::string theme_mode           = "System";
    std::string design_style         = "M3Expressive";
    int         accent_index         = 0;
    bool        use_dynamic_color    = true;
    int         auto_refresh_minutes = 15;
    bool        keep_alive_enabled   = true;
};

struct ExportedAccount {
    std::string account_id;
    std::string email;
    std::string display_name;
    int         provider            = 0; // 0=IMAP_SMTP, 1=GMAIL, 2=OUTLOOK
    int         auth_kind           = 0; // 0=PASSWORD, 1=OAUTH2_XOAUTH2
    std::string password;
    std::string access_token;
    std::string refresh_token;
    int64_t     token_expires_at_ms = 0;
    std::string oauth_client_id;
    std::string oauth_tenant        = "consumers";
    std::string imap_host;
    int         imap_port           = 993;
    std::string smtp_host;
    int         smtp_port           = 465;
    bool        direct_proxy        = false;
};

struct ConfigPayload {
    int                          version              = kExportVersion;
    bool                         includes_credentials = false;
    ExportedSettings             settings;
    std::vector<ExportedAccount> accounts;
};

enum class ActionKind {
    Invalid = 0,
    ImportConfig,
    Compose
};

struct ParsedUri {
    ActionKind    kind = ActionKind::Invalid;
    ConfigPayload import_payload;
    std::string   compose_to;
    std::string   compose_subject;
    std::string   compose_body;
    std::string   error;
};

// ============================================================================
// Base64URL (RFC 4648 Section 5, unpadded) & Percent Encoding
// ============================================================================

inline std::string Base64UrlEncode(std::string_view input) {
    static constexpr char kAlpha[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((input.size() * 4 + 2) / 3);
    size_t i = 0;
    while (i < input.size()) {
        uint32_t b0 = static_cast<uint8_t>(input[i]);
        bool has1 = (i + 1) < input.size();
        bool has2 = (i + 2) < input.size();
        uint32_t b1 = has1 ? static_cast<uint8_t>(input[i + 1]) : 0;
        uint32_t b2 = has2 ? static_cast<uint8_t>(input[i + 2]) : 0;

        out.push_back(kAlpha[(b0 >> 2) & 0x3F]);
        out.push_back(kAlpha[((b0 & 0x03) << 4) | ((b1 >> 4) & 0x0F)]);
        if (has1) out.push_back(kAlpha[((b1 & 0x0F) << 2) | ((b2 >> 6) & 0x03)]);
        if (has2) out.push_back(kAlpha[b2 & 0x3F]);
        i += 3;
    }
    return out;
}

inline std::string Base64UrlDecode(std::string_view input) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    std::string clean;
    clean.reserve(input.size());
    for (char c : input) {
        if (val(c) >= 0) clean.push_back(c);
    }
    std::string out;
    out.reserve((clean.size() * 3) / 4);
    size_t i = 0;
    while (i + 1 < clean.size()) {
        int a = val(clean[i]);
        int b = val(clean[i + 1]);
        int c = (i + 2 < clean.size()) ? val(clean[i + 2]) : -1;
        int d = (i + 3 < clean.size()) ? val(clean[i + 3]) : -1;
        if (a < 0 || b < 0) break;
        out.push_back(static_cast<char>((a << 2) | (b >> 4)));
        if (c >= 0) {
            out.push_back(static_cast<char>(((b & 0x0F) << 4) | (c >> 2)));
            if (d >= 0) {
                out.push_back(static_cast<char>(((c & 0x03) << 6) | d));
            }
        }
        i += 4;
    }
    return out;
}

inline std::string PercentEncode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size() + 16);
    for (unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

inline std::string PercentDecode(std::string_view text) {
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') {
            out.push_back(' ');
        } else if (text[i] == '%' && i + 2 < text.size()) {
            int hi = hex(text[i + 1]);
            int lo = hex(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            } else {
                out.push_back(text[i]);
            }
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

// ============================================================================
// Minimal JSON Encoder / Decoder (Byte-compatible with CMP BurnMailUri.kt)
// ============================================================================

namespace detail {

inline void AppendJsonString(std::string& out, std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

struct JsonCursor {
    std::string_view src;
    size_t           pos = 0;

    void SkipWs() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) {
            ++pos;
        }
    }

    bool Consume(char ch) {
        SkipWs();
        if (pos < src.size() && src[pos] == ch) {
            ++pos;
            return true;
        }
        return false;
    }

    char Peek() {
        SkipWs();
        return pos < src.size() ? src[pos] : '\0';
    }

    bool ReadString(std::string& out) {
        SkipWs();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < src.size()) {
                char esc = src[pos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u':
                        if (pos + 4 <= src.size()) {
                            unsigned int cp = 0;
                            for (int k = 0; k < 4; ++k) {
                                char h = src[pos++];
                                cp <<= 4;
                                if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                                else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                            }
                            if (cp < 0x80) {
                                out.push_back(static_cast<char>(cp));
                            } else if (cp < 0x800) {
                                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                        }
                        break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ReadInt64(int64_t& out) {
        SkipWs();
        size_t start = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
        size_t digits = pos;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        if (pos == digits) {
            pos = start;
            return false;
        }
        out = std::strtoll(std::string(src.substr(start, pos - start)).c_str(), nullptr, 10);
        return true;
    }

    bool ReadBool(bool& out) {
        SkipWs();
        if (src.substr(pos, 4) == "true") {
            pos += 4;
            out = true;
            return true;
        }
        if (src.substr(pos, 5) == "false") {
            pos += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool SkipValue() {
        char c = Peek();
        if (c == '"') {
            std::string tmp;
            return ReadString(tmp);
        }
        if (c == '{') {
            ++pos;
            if (Consume('}')) return true;
            while (pos < src.size()) {
                std::string k;
                if (!ReadString(k) || !Consume(':') || !SkipValue()) return false;
                if (Consume('}')) return true;
                if (!Consume(',')) return false;
            }
            return false;
        }
        if (c == '[') {
            ++pos;
            if (Consume(']')) return true;
            while (pos < src.size()) {
                if (!SkipValue()) return false;
                if (Consume(']')) return true;
                if (!Consume(',')) return false;
            }
            return false;
        }
        if (c == 't' && src.substr(pos, 4) == "true")  { pos += 4; return true; }
        if (c == 'f' && src.substr(pos, 5) == "false") { pos += 5; return true; }
        if (c == 'n' && src.substr(pos, 4) == "null")  { pos += 4; return true; }
        size_t start = pos;
        while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) ||
               src[pos] == '-' || src[pos] == '+' || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E')) {
            ++pos;
        }
        return pos > start;
    }
};

} // namespace detail

inline std::string EncodePayloadJson(const ConfigPayload& payload, bool include_credentials) {
    std::string json;
    json.reserve(512);
    json += "{";
    bool first_top = true;
    auto sep_top = [&]() { if (!first_top) json += ","; first_top = false; };

    sep_top();
    json += "\"v\":" + std::to_string(payload.version > 0 ? payload.version : kExportVersion);

    if (include_credentials) {
        sep_top();
        json += "\"c\":true";
    }

    if (payload.settings.present) {
        sep_top();
        json += "\"s\":{";
        bool fs = true;
        auto seps = [&]() { if (!fs) json += ","; fs = false; };
        if (payload.settings.theme_mode != "System") {
            seps(); json += "\"tm\":"; detail::AppendJsonString(json, payload.settings.theme_mode);
        }
        if (payload.settings.design_style != "M3Expressive") {
            seps(); json += "\"ds\":"; detail::AppendJsonString(json, payload.settings.design_style);
        }
        if (payload.settings.accent_index != 0) {
            seps(); json += "\"ai\":" + std::to_string(payload.settings.accent_index);
        }
        if (!payload.settings.use_dynamic_color) {
            seps(); json += "\"dc\":false";
        }
        if (payload.settings.auto_refresh_minutes != 15) {
            seps(); json += "\"ar\":" + std::to_string(payload.settings.auto_refresh_minutes);
        }
        if (!payload.settings.keep_alive_enabled) {
            seps(); json += "\"ka\":false";
        }
        json += "}";
    }

    if (!payload.accounts.empty()) {
        sep_top();
        json += "\"a\":[";
        for (size_t idx = 0; idx < payload.accounts.size(); ++idx) {
            if (idx > 0) json += ",";
            const auto& a = payload.accounts[idx];
            json += "{";
            bool fa = true;
            auto sepa = [&]() { if (!fa) json += ","; fa = false; };
            if (!a.account_id.empty()) { sepa(); json += "\"id\":"; detail::AppendJsonString(json, a.account_id); }
            if (!a.email.empty())      { sepa(); json += "\"em\":"; detail::AppendJsonString(json, a.email); }
            if (!a.display_name.empty()){ sepa(); json += "\"dn\":"; detail::AppendJsonString(json, a.display_name); }
            if (a.provider != 0)       { sepa(); json += "\"pr\":" + std::to_string(a.provider); }
            if (a.auth_kind != 0)      { sepa(); json += "\"ak\":" + std::to_string(a.auth_kind); }
            if (include_credentials) {
                if (!a.password.empty()) { sepa(); json += "\"pw\":"; detail::AppendJsonString(json, a.password); }
                // For OAuth accounts, omit short-lived access_token (1.5KB+ JWT) and export only refresh_token!
                if (!a.refresh_token.empty()) {
                    sepa(); json += "\"rt\":"; detail::AppendJsonString(json, a.refresh_token);
                } else if (!a.access_token.empty()) {
                    sepa(); json += "\"at\":"; detail::AppendJsonString(json, a.access_token);
                    if (a.token_expires_at_ms > 0) { sepa(); json += "\"te\":" + std::to_string(a.token_expires_at_ms); }
                }
            }
            if (!a.oauth_client_id.empty()) { sepa(); json += "\"ci\":"; detail::AppendJsonString(json, a.oauth_client_id); }
            if (!a.oauth_tenant.empty() && a.oauth_tenant != "consumers") {
                sepa(); json += "\"tn\":"; detail::AppendJsonString(json, a.oauth_tenant);
            }
            if (!a.imap_host.empty()) { sepa(); json += "\"ih\":"; detail::AppendJsonString(json, a.imap_host); }
            if (a.imap_port != 993 && a.imap_port > 0) { sepa(); json += "\"ip\":" + std::to_string(a.imap_port); }
            if (!a.smtp_host.empty()) { sepa(); json += "\"sh\":"; detail::AppendJsonString(json, a.smtp_host); }
            if (a.smtp_port != 465 && a.smtp_port > 0) { sepa(); json += "\"sp\":" + std::to_string(a.smtp_port); }
            if (a.direct_proxy)       { sepa(); json += "\"dp\":true"; }
            json += "}";
        }
        json += "]";
    }
    json += "}";
    return json;
}

inline std::string EncodeImportUri(const ConfigPayload& payload, bool include_credentials) {
    std::string json = EncodePayloadJson(payload, include_credentials);
    return std::string(kScheme) + "://import?v=" + std::to_string(kExportVersion) + "&d=" + Base64UrlEncode(json);
}

inline ParsedUri ParseBurnMailUri(std::string_view raw) {
    ParsedUri result;
    // Trim leading/trailing whitespace
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.remove_suffix(1);

    const std::string_view prefix = "burnmail://";
    if (raw.size() < prefix.size()) {
        result.error = "URI must start with burnmail://";
        return result;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(raw[i])) != prefix[i]) {
            result.error = "URI must start with burnmail://";
            return result;
        }
    }
    std::string_view rest = raw.substr(prefix.size());
    size_t qpos = rest.find('?');
    std::string action(qpos == std::string_view::npos ? rest : rest.substr(0, qpos));
    while (!action.empty() && action.back() == '/') action.pop_back();
    for (char& c : action) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::string_view query = (qpos == std::string_view::npos) ? std::string_view{} : rest.substr(qpos + 1);
    std::vector<std::pair<std::string, std::string>> params;
    size_t start = 0;
    while (start <= query.size()) {
        size_t amp = query.find('&', start);
        std::string_view pair = (amp == std::string_view::npos) ? query.substr(start) : query.substr(start, amp - start);
        if (!pair.empty()) {
            size_t eq = pair.find('=');
            std::string k = PercentDecode(eq == std::string_view::npos ? pair : pair.substr(0, eq));
            for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::string v = (eq == std::string_view::npos) ? std::string{} : PercentDecode(pair.substr(eq + 1));
            params.emplace_back(std::move(k), std::move(v));
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }

    auto get_param = [&](std::string_view k) -> std::string {
        for (const auto& kv : params) {
            if (kv.first == k) return kv.second;
        }
        return {};
    };

    if (action == "compose" || action == "mailto") {
        result.kind            = ActionKind::Compose;
        result.compose_to      = get_param("to");
        result.compose_subject = get_param("subject");
        result.compose_body    = get_param("body");
        return result;
    }

    if (action == "import" || action == "config" || action == "sync") {
        std::string d = get_param("d");
        if (d.empty()) d = get_param("data");
        if (d.empty()) {
            result.error = "Missing configuration payload (?d=...)";
            return result;
        }
        std::string json = Base64UrlDecode(d);
        if (json.empty()) {
            result.error = "Invalid Base64URL payload";
            return result;
        }
        detail::JsonCursor cur{json, 0};
        if (!cur.Consume('{')) {
            result.error = "Invalid JSON object";
            return result;
        }
        ConfigPayload payload;
        if (!cur.Consume('}')) {
            while (cur.pos < cur.src.size()) {
                std::string key;
                if (!cur.ReadString(key) || !cur.Consume(':')) {
                    result.error = "Malformed JSON key";
                    return result;
                }
                if (key == "v") {
                    int64_t v = 1;
                    if (!cur.ReadInt64(v)) { result.error = "Bad version"; return result; }
                    payload.version = static_cast<int>(v);
                } else if (key == "c") {
                    if (!cur.ReadBool(payload.includes_credentials)) { result.error = "Bad bool"; return result; }
                } else if (key == "s") {
                    if (cur.Peek() == '{') {
                        cur.Consume('{');
                        payload.settings.present = true;
                        if (!cur.Consume('}')) {
                            while (cur.pos < cur.src.size()) {
                                std::string sk;
                                if (!cur.ReadString(sk) || !cur.Consume(':')) { result.error = "Bad settings"; return result; }
                                if (sk == "tm") cur.ReadString(payload.settings.theme_mode);
                                else if (sk == "ds") cur.ReadString(payload.settings.design_style);
                                else if (sk == "ai") { int64_t n = 0; cur.ReadInt64(n); payload.settings.accent_index = static_cast<int>(n); }
                                else if (sk == "dc") cur.ReadBool(payload.settings.use_dynamic_color);
                                else if (sk == "ar") { int64_t n = 15; cur.ReadInt64(n); payload.settings.auto_refresh_minutes = static_cast<int>(n); }
                                else if (sk == "ka") cur.ReadBool(payload.settings.keep_alive_enabled);
                                else cur.SkipValue();
                                if (cur.Consume('}')) break;
                                if (!cur.Consume(',')) { result.error = "Bad settings delimiter"; return result; }
                            }
                        }
                    } else {
                        cur.SkipValue();
                    }
                } else if (key == "a") {
                    if (!cur.Consume('[')) { result.error = "Bad accounts array"; return result; }
                    if (!cur.Consume(']')) {
                        while (cur.pos < cur.src.size()) {
                            if (!cur.Consume('{')) { result.error = "Bad account object"; return result; }
                            ExportedAccount acc;
                            if (!cur.Consume('}')) {
                                while (cur.pos < cur.src.size()) {
                                    std::string ak;
                                    if (!cur.ReadString(ak) || !cur.Consume(':')) { result.error = "Bad account key"; return result; }
                                    if (ak == "id") cur.ReadString(acc.account_id);
                                    else if (ak == "em") cur.ReadString(acc.email);
                                    else if (ak == "dn") cur.ReadString(acc.display_name);
                                    else if (ak == "pr") { int64_t n = 0; cur.ReadInt64(n); acc.provider = static_cast<int>(n); }
                                    else if (ak == "ak") { int64_t n = 0; cur.ReadInt64(n); acc.auth_kind = static_cast<int>(n); }
                                    else if (ak == "pw") cur.ReadString(acc.password);
                                    else if (ak == "at") cur.ReadString(acc.access_token);
                                    else if (ak == "rt") cur.ReadString(acc.refresh_token);
                                    else if (ak == "te") cur.ReadInt64(acc.token_expires_at_ms);
                                    else if (ak == "ci") cur.ReadString(acc.oauth_client_id);
                                    else if (ak == "tn") cur.ReadString(acc.oauth_tenant);
                                    else if (ak == "ih") cur.ReadString(acc.imap_host);
                                    else if (ak == "ip") { int64_t n = 993; cur.ReadInt64(n); acc.imap_port = static_cast<int>(n); }
                                    else if (ak == "sh") cur.ReadString(acc.smtp_host);
                                    else if (ak == "sp") { int64_t n = 465; cur.ReadInt64(n); acc.smtp_port = static_cast<int>(n); }
                                    else if (ak == "dp") cur.ReadBool(acc.direct_proxy);
                                    else cur.SkipValue();
                                    if (cur.Consume('}')) break;
                                    if (!cur.Consume(',')) { result.error = "Bad account delimiter"; return result; }
                                }
                            }
                            payload.accounts.push_back(std::move(acc));
                            if (cur.Consume(']')) break;
                            if (!cur.Consume(',')) { result.error = "Bad accounts delimiter"; return result; }
                        }
                    }
                } else {
                    cur.SkipValue();
                }
                if (cur.Consume('}')) break;
                if (!cur.Consume(',')) { result.error = "Bad top-level delimiter"; return result; }
            }
        }
        if (payload.version > kExportVersion) {
            result.error = "Unsupported export payload version";
            return result;
        }
        result.kind           = ActionKind::ImportConfig;
        result.import_payload = std::move(payload);
        return result;
    }

    result.error = "Unknown burnmail:// action: " + action;
    return result;
}

template <typename SavedAccountVec>
inline ConfigPayload BuildConfigPayloadFromAccounts(
    const SavedAccountVec& accounts,
    int auto_refresh_minutes = 15,
    const std::string& theme_mode = "System",
    const std::string& design_style = "M3Expressive")
{
    ConfigPayload p{};
    p.version = kExportVersion;
    p.settings.present = true;
    p.settings.theme_mode = theme_mode;
    p.settings.design_style = design_style;
    p.settings.auto_refresh_minutes = auto_refresh_minutes;
    p.settings.keep_alive_enabled = true;
    p.accounts.reserve(accounts.size());
    for (const auto& a : accounts) {
        ExportedAccount ea{};
        ea.account_id          = a.account_id;
        ea.email               = a.email;
        ea.display_name        = a.display_name;
        ea.provider            = a.provider;
        ea.auth_kind           = a.auth_kind;
        ea.password            = a.password;
        ea.access_token        = a.access_token;
        ea.refresh_token       = a.refresh_token;
        ea.token_expires_at_ms = a.token_expires_at_ms;
        ea.oauth_client_id     = a.oauth_client_id;
        ea.oauth_tenant        = a.oauth_tenant;
        ea.imap_host           = a.imap_host;
        ea.imap_port           = static_cast<int>(a.imap_port);
        ea.smtp_host           = a.smtp_host;
        ea.smtp_port           = static_cast<int>(a.smtp_port);
        ea.direct_proxy        = a.direct_proxy;
        p.accounts.push_back(std::move(ea));
    }
    return p;
}

#ifdef _WIN32
/**
 * Registers the `burnmail://` URL protocol handler under HKCU\Software\Classes\burnmail
 * (per-user, zero administrator privileges required!).
 */
inline bool RegisterWindowsUrlProtocol(const std::wstring& launcher_exe_path) {
    if (launcher_exe_path.empty()) return false;

    auto set_sz = [](const wchar_t* subkey, const wchar_t* name, const std::wstring& value) -> bool {
        DWORD cb = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        return RegSetKeyValueW(HKEY_CURRENT_USER, subkey, name, REG_SZ, value.c_str(), cb) == ERROR_SUCCESS;
    };

    const wchar_t* root = L"Software\\Classes\\burnmail";
    if (!set_sz(root, nullptr, L"URL:BurnMail Protocol")) return false;
    if (!set_sz(root, L"URL Protocol", L"")) return false;

    std::wstring icon_val = L"\"" + launcher_exe_path + L"\",0";
    set_sz(L"Software\\Classes\\burnmail\\DefaultIcon", nullptr, icon_val);

    std::wstring cmd_val = L"\"" + launcher_exe_path + L"\" \"%1\"";
    return set_sz(L"Software\\Classes\\burnmail\\shell\\open\\command", nullptr, cmd_val);
}

inline bool IsBurnMailUriArgW(std::wstring_view arg) {
    constexpr std::wstring_view kPref = L"burnmail://";
    if (arg.size() < kPref.size()) return false;
    for (size_t i = 0; i < kPref.size(); ++i) {
        wchar_t ch = arg[i];
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
        if (ch != kPref[i]) return false;
    }
    return true;
}
#endif

} // namespace BurnMail::Uri
