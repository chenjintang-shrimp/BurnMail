#pragma once

#include <burnmail/burnmail.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#include <shellapi.h>
#else
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace BurnMail::UiCommon {

// ============================================================================
// Auto-Refresh Interval Presets & Cross-UI Persistence (Default: 15 minutes)
// ============================================================================

inline constexpr std::array<int, 5> kAutoRefreshPresets = { 0, 5, 15, 30, 60 };
inline constexpr int kDefaultAutoRefreshMinutes = 15;

inline int NormalizeAutoRefreshMinutes(int minutes) {
    if (minutes <= 0) return 0;
    if (minutes > 1440) return 1440;
    return minutes;
}

inline int AutoRefreshPresetIndex(int minutes) {
    minutes = NormalizeAutoRefreshMinutes(minutes);
    for (size_t i = 0; i < kAutoRefreshPresets.size(); ++i) {
        if (kAutoRefreshPresets[i] == minutes) return static_cast<int>(i);
    }
    return 2; // 15 min
}

inline int NextAutoRefreshPreset(int current_minutes) {
    int idx = AutoRefreshPresetIndex(current_minutes);
    return kAutoRefreshPresets[(static_cast<size_t>(idx) + 1) % kAutoRefreshPresets.size()];
}

inline std::string FormatAutoRefreshLabel(int minutes) {
    minutes = NormalizeAutoRefreshMinutes(minutes);
    if (minutes == 0) return "Off";
    return std::to_string(minutes) + " min";
}

inline std::wstring FormatAutoRefreshLabelW(int minutes) {
    minutes = NormalizeAutoRefreshMinutes(minutes);
    if (minutes == 0) return L"Off";
    return std::to_wstring(minutes) + L" min";
}

#ifdef _WIN32
inline int LoadAutoRefreshMinutes() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\BurnMail", 0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return kDefaultAutoRefreshMinutes;
    }
    DWORD val = static_cast<DWORD>(kDefaultAutoRefreshMinutes);
    DWORD type = 0;
    DWORD size = sizeof(val);
    LONG rc = RegQueryValueExW(hkey, L"AutoRefreshMinutes", nullptr, &type,
                               reinterpret_cast<LPBYTE>(&val), &size);
    RegCloseKey(hkey);
    if (rc != ERROR_SUCCESS || type != REG_DWORD) {
        return kDefaultAutoRefreshMinutes;
    }
    return NormalizeAutoRefreshMinutes(static_cast<int>(val));
}

inline void SaveAutoRefreshMinutes(int minutes) {
    minutes = NormalizeAutoRefreshMinutes(minutes);
    HKEY hkey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\BurnMail", 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hkey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    DWORD val = static_cast<DWORD>(minutes);
    RegSetValueExW(hkey, L"AutoRefreshMinutes", 0, REG_DWORD,
                   reinterpret_cast<const BYTE*>(&val), sizeof(val));
    RegCloseKey(hkey);
}
#else
inline std::filesystem::path LinuxConfigDir() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0]) {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = std::filesystem::path(home ? home : ".") / ".config";
    }
    std::filesystem::path dir = base / "burnmail";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

inline int LoadAutoRefreshMinutes() {
    std::ifstream ifs(LinuxConfigDir() / "settings.conf");
    std::string line;
    while (std::getline(ifs, line)) {
        const std::string prefix = "auto_refresh_minutes=";
        if (line.rfind(prefix, 0) == 0) {
            try {
                return NormalizeAutoRefreshMinutes(std::stoi(line.substr(prefix.size())));
            } catch (...) {
                return kDefaultAutoRefreshMinutes;
            }
        }
    }
    return kDefaultAutoRefreshMinutes;
}

inline void SaveAutoRefreshMinutes(int minutes) {
    minutes = NormalizeAutoRefreshMinutes(minutes);
    auto path = LinuxConfigDir() / "settings.conf";
    std::vector<std::string> lines;
    bool updated = false;
    {
        std::ifstream ifs(path);
        std::string line;
        while (std::getline(ifs, line)) {
            if (line.rfind("auto_refresh_minutes=", 0) == 0) {
                lines.push_back("auto_refresh_minutes=" + std::to_string(minutes));
                updated = true;
            } else if (!line.empty()) {
                lines.push_back(line);
            }
        }
    }
    if (!updated) {
        lines.push_back("auto_refresh_minutes=" + std::to_string(minutes));
    }
    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs) return;
    for (const auto& l : lines) ofs << l << '\n';
}
#endif

// ============================================================================
// System Browser Launcher (Zero Shell Injection)
// ============================================================================

inline bool OpenSystemBrowser(const std::string& url) {
    if (url.empty()) return false;
#ifdef _WIN32
    int len = MultiByteToWideChar(CP_UTF8, 0, url.data(), static_cast<int>(url.size()), nullptr, 0);
    if (len <= 0) return false;
    std::wstring wurl(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url.data(), static_cast<int>(url.size()), wurl.data(), len);
    HINSTANCE res = ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
#else
    pid_t pid = ::fork();
    if (pid == 0) {
        ::execlp("xdg-open", "xdg-open", url.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    return pid > 0;
#endif
}

// ============================================================================
// Shared Cross-UI Vault Implementation (Chunked WinCred + Linux 0600 TSV)
// ============================================================================

namespace detail {

inline std::string SanitizeSingleLine(std::string s) {
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) {
        return c == '\r' || c == '\n' || c == '\t';
    }), s.end());
    return s;
}

#ifdef _WIN32
inline constexpr wchar_t kLegacyTargetName[]       = L"BurnMail.Fluent2.PrimaryAccount";
inline constexpr wchar_t kIndexTargetName[]        = L"BurnMail.Fluent2.AccountsIndex";
inline constexpr wchar_t kAccountPrefix[]          = L"BurnMail.Fluent2.Account.";
inline constexpr wchar_t kOAuthAccessPrefix[]      = L"BurnMail.Fluent2.OAuthAccess.";
inline constexpr wchar_t kOAuthRefreshPrefix[]     = L"BurnMail.Fluent2.OAuthRefresh.";
inline constexpr size_t  kMaxCredChunkBytes        = 1800; // Safely below CRED_MAX_CREDENTIAL_BLOB_SIZE (2560)
inline constexpr int     kMaxCredChunks            = 12;

inline std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline std::string WToUtf8(const wchar_t* s) {
    if (!s || s[0] == L'\0') return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), len, nullptr, nullptr);
    return out;
}

inline bool WriteRawCred(const std::wstring& target, const std::wstring& user, const std::string& blob) {
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(target.c_str());
    cred.UserName = const_cast<LPWSTR>(user.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(blob.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) != FALSE;
}

inline bool ReadRawCred(const std::wstring& target, std::string& out_user, std::string& out_blob) {
    PCREDENTIALW pcred = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &pcred) || !pcred) {
        return false;
    }
    out_user = WToUtf8(pcred->UserName);
    if (pcred->CredentialBlob && pcred->CredentialBlobSize > 0) {
        out_blob.assign(reinterpret_cast<const char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
    } else {
        out_blob.clear();
    }
    CredFree(pcred);
    return true;
}

inline void DeleteChunkedCred(const wchar_t* prefix, const std::string& account_id) {
    std::wstring base = std::wstring(prefix) + Utf8ToW(account_id) + L".";
    for (int i = 0; i < kMaxCredChunks; ++i) {
        std::wstring target = base + std::to_wstring(i);
        if (!CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) && i > 0) {
            // Keep cleaning up to a couple of slots in case of non-contiguous leftovers
            if (i >= 4) break;
        }
    }
}

inline bool WriteChunkedCred(const wchar_t* prefix, const std::string& account_id,
                             const std::string& user, const std::string& value) {
    if (value.empty()) {
        DeleteChunkedCred(prefix, account_id);
        return true;
    }
    std::wstring base = std::wstring(prefix) + Utf8ToW(account_id) + L".";
    std::wstring wuser = Utf8ToW(user);
    int chunk_idx = 0;
    for (size_t pos = 0; pos < value.size() && chunk_idx < kMaxCredChunks; pos += kMaxCredChunkBytes, ++chunk_idx) {
        std::string chunk = value.substr(pos, std::min(kMaxCredChunkBytes, value.size() - pos));
        if (!WriteRawCred(base + std::to_wstring(chunk_idx), wuser, chunk)) {
            return false;
        }
    }
    // Remove any leftover trailing chunks from a previous longer token
    for (int i = chunk_idx; i < kMaxCredChunks; ++i) {
        std::wstring target = base + std::to_wstring(i);
        if (!CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0)) {
            break;
        }
    }
    return true;
}

inline std::string ReadChunkedCred(const wchar_t* prefix, const std::string& account_id) {
    std::wstring base = std::wstring(prefix) + Utf8ToW(account_id) + L".";
    std::string combined;
    for (int i = 0; i < kMaxCredChunks; ++i) {
        std::string u, chunk;
        if (!ReadRawCred(base + std::to_wstring(i), u, chunk)) {
            break;
        }
        combined += chunk;
    }
    return combined;
}

inline std::vector<std::string> ReadAccountIds() {
    std::string user, blob;
    std::vector<std::string> ids;
    if (!ReadRawCred(kIndexTargetName, user, blob)) return ids;
    std::istringstream iss(blob);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) ids.push_back(line);
    }
    return ids;
}

inline bool WriteAccountIds(const std::vector<std::string>& ids) {
    std::string blob;
    for (const auto& id : ids) blob += id + "\n";
    return WriteRawCred(kIndexTargetName, L"burnmail", blob);
}
#endif

} // namespace detail

template <typename SavedAccountT>
std::vector<SavedAccountT> LoadAccountsFromVaultImpl();

template <typename SavedAccountT>
bool SaveAccountToVaultImpl(const SavedAccountT& acc);

template <typename SavedAccountT>
void RemoveAccountFromVaultImpl(const std::string& account_id);

template <typename SavedAccountT>
bool SaveAccountToVaultImpl(const SavedAccountT& acc) {
    if (acc.account_id.empty() || acc.email.empty()) return false;
#ifdef _WIN32
    const bool is_oauth = (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2);
    std::string blob = detail::SanitizeSingleLine(acc.display_name) + "\n"
        + detail::SanitizeSingleLine(acc.imap_host) + "\n"
        + std::to_string(acc.imap_port) + "\n"
        + detail::SanitizeSingleLine(acc.smtp_host) + "\n"
        + std::to_string(acc.smtp_port) + "\n"
        + (acc.direct_proxy ? "1" : "0") + "\n"
        + (is_oauth ? std::string() : detail::SanitizeSingleLine(acc.password)) + "\n"
        + std::to_string(acc.auth_kind) + "\n"
        + std::to_string(acc.provider) + "\n"
        + detail::SanitizeSingleLine(acc.oauth_client_id) + "\n"
        + detail::SanitizeSingleLine(acc.oauth_tenant) + "\n"
        + std::to_string(acc.token_expires_at_ms);

    std::wstring target = std::wstring(detail::kAccountPrefix) + detail::Utf8ToW(acc.account_id);
    if (!detail::WriteRawCred(target, detail::Utf8ToW(acc.email), blob)) {
        return false;
    }

    if (is_oauth) {
        if (!detail::WriteChunkedCred(detail::kOAuthAccessPrefix, acc.account_id, acc.email, acc.access_token)) {
            return false;
        }
        if (!detail::WriteChunkedCred(detail::kOAuthRefreshPrefix, acc.account_id, acc.email, acc.refresh_token)) {
            return false;
        }
    } else {
        detail::DeleteChunkedCred(detail::kOAuthAccessPrefix, acc.account_id);
        detail::DeleteChunkedCred(detail::kOAuthRefreshPrefix, acc.account_id);
    }

    auto ids = detail::ReadAccountIds();
    if (std::find(ids.begin(), ids.end(), acc.account_id) == ids.end()) {
        ids.push_back(acc.account_id);
        detail::WriteAccountIds(ids);
    }
    return true;
#else
    auto all = LoadAccountsFromVaultImpl<SavedAccountT>();
    bool updated = false;
    for (auto& ex : all) {
        if (ex.account_id == acc.account_id) {
            ex = acc;
            updated = true;
            break;
        }
    }
    if (!updated) all.push_back(acc);

    auto p = LinuxConfigDir() / "accounts.tsv";
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return false;
    for (const auto& a : all) {
        ofs << detail::SanitizeSingleLine(a.account_id) << '\t'
            << detail::SanitizeSingleLine(a.email) << '\t'
            << detail::SanitizeSingleLine(a.display_name) << '\t'
            << detail::SanitizeSingleLine(a.imap_host) << '\t'
            << a.imap_port << '\t'
            << detail::SanitizeSingleLine(a.smtp_host) << '\t'
            << a.smtp_port << '\t'
            << (a.direct_proxy ? '1' : '0') << '\t'
            << detail::SanitizeSingleLine(a.password) << '\t'
            << a.auth_kind << '\t'
            << a.provider << '\t'
            << detail::SanitizeSingleLine(a.oauth_client_id) << '\t'
            << detail::SanitizeSingleLine(a.oauth_tenant) << '\t'
            << a.token_expires_at_ms << '\t'
            << detail::SanitizeSingleLine(a.access_token) << '\t'
            << detail::SanitizeSingleLine(a.refresh_token) << '\n';
    }
    ofs.close();
    ::chmod(p.c_str(), 0600);
    return true;
#endif
}

template <typename SavedAccountT>
std::vector<SavedAccountT> LoadAccountsFromVaultImpl() {
    std::vector<SavedAccountT> result;
#ifdef _WIN32
    auto ids = detail::ReadAccountIds();
    for (const auto& id : ids) {
        std::string user, blob;
        if (!detail::ReadRawCred(std::wstring(detail::kAccountPrefix) + detail::Utf8ToW(id), user, blob)) {
            continue;
        }
        std::istringstream iss(blob);
        SavedAccountT out{};
        std::string imap_port_s, smtp_port_s, direct_s;
        out.account_id = id;
        out.email = user;
        if (!std::getline(iss, out.display_name)) continue;
        if (!std::getline(iss, out.imap_host)) continue;
        if (!std::getline(iss, imap_port_s)) continue;
        if (!std::getline(iss, out.smtp_host)) continue;
        if (!std::getline(iss, smtp_port_s)) continue;
        if (!std::getline(iss, direct_s)) continue;
        std::getline(iss, out.password);

        // Optional OAuth2 metadata lines (backwards-compatible with 7-line password entries)
        std::string auth_s, prov_s, exp_s;
        if (std::getline(iss, auth_s)) {
            try { out.auth_kind = std::stoi(auth_s); } catch (...) { out.auth_kind = 0; }
        }
        if (std::getline(iss, prov_s)) {
            try { out.provider = std::stoi(prov_s); } catch (...) { out.provider = 0; }
        }
        std::getline(iss, out.oauth_client_id);
        std::getline(iss, out.oauth_tenant);
        if (std::getline(iss, exp_s)) {
            try { out.token_expires_at_ms = std::stoll(exp_s); } catch (...) { out.token_expires_at_ms = 0; }
        }

        try { out.imap_port = static_cast<uint16_t>(std::stoi(imap_port_s)); } catch (...) { out.imap_port = 993; }
        try { out.smtp_port = static_cast<uint16_t>(std::stoi(smtp_port_s)); } catch (...) { out.smtp_port = 465; }
        out.direct_proxy = (direct_s == "1");

        if (out.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) {
            out.access_token = detail::ReadChunkedCred(detail::kOAuthAccessPrefix, id);
            out.refresh_token = detail::ReadChunkedCred(detail::kOAuthRefreshPrefix, id);
        }

        if (!out.email.empty() && !out.imap_host.empty()) {
            result.push_back(std::move(out));
        }
    }

    // Legacy single-account migration
    if (result.empty()) {
        std::string user, blob;
        if (detail::ReadRawCred(detail::kLegacyTargetName, user, blob)) {
            std::istringstream iss(blob);
            SavedAccountT legacy{};
            legacy.account_id = user;
            legacy.email = user;
            std::string direct_s;
            if (std::getline(iss, legacy.imap_host)
                && std::getline(iss, legacy.smtp_host)
                && std::getline(iss, direct_s)) {
                std::getline(iss, legacy.password);
                legacy.direct_proxy = (direct_s == "1");
                if (!legacy.email.empty() && !legacy.imap_host.empty()) {
                    SaveAccountToVaultImpl(legacy);
                    CredDeleteW(detail::kLegacyTargetName, CRED_TYPE_GENERIC, 0);
                    result.push_back(std::move(legacy));
                }
            }
        }
    }
#else
    std::ifstream ifs(LinuxConfigDir() / "accounts.tsv");
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        std::istringstream iss(line);
        SavedAccountT a{};
        std::string ip, sp, dp, auth_s, prov_s, exp_s;
        if (!std::getline(iss, a.account_id, '\t')) continue;
        if (!std::getline(iss, a.email, '\t')) continue;
        if (!std::getline(iss, a.display_name, '\t')) continue;
        if (!std::getline(iss, a.imap_host, '\t')) continue;
        if (!std::getline(iss, ip, '\t')) continue;
        if (!std::getline(iss, a.smtp_host, '\t')) continue;
        if (!std::getline(iss, sp, '\t')) continue;
        if (!std::getline(iss, dp, '\t')) continue;
        if (!std::getline(iss, a.password, '\t')) {
            // 9-field legacy password line without trailing tab
        }
        if (std::getline(iss, auth_s, '\t')) {
            try { a.auth_kind = std::stoi(auth_s); } catch (...) { a.auth_kind = 0; }
        }
        if (std::getline(iss, prov_s, '\t')) {
            try { a.provider = std::stoi(prov_s); } catch (...) { a.provider = 0; }
        }
        std::getline(iss, a.oauth_client_id, '\t');
        std::getline(iss, a.oauth_tenant, '\t');
        if (std::getline(iss, exp_s, '\t')) {
            try { a.token_expires_at_ms = std::stoll(exp_s); } catch (...) { a.token_expires_at_ms = 0; }
        }
        std::getline(iss, a.access_token, '\t');
        std::getline(iss, a.refresh_token);

        try { a.imap_port = static_cast<uint16_t>(std::stoi(ip)); } catch (...) { a.imap_port = 993; }
        try { a.smtp_port = static_cast<uint16_t>(std::stoi(sp)); } catch (...) { a.smtp_port = 465; }
        a.direct_proxy = (dp == "1");
        if (!a.email.empty() && !a.imap_host.empty()) result.push_back(std::move(a));
    }
#endif
    return result;
}

template <typename SavedAccountT>
void RemoveAccountFromVaultImpl(const std::string& account_id) {
    if (account_id.empty()) return;
#ifdef _WIN32
    std::wstring target = std::wstring(detail::kAccountPrefix) + detail::Utf8ToW(account_id);
    CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0);
    detail::DeleteChunkedCred(detail::kOAuthAccessPrefix, account_id);
    detail::DeleteChunkedCred(detail::kOAuthRefreshPrefix, account_id);

    auto ids = detail::ReadAccountIds();
    ids.erase(std::remove(ids.begin(), ids.end(), account_id), ids.end());
    detail::WriteAccountIds(ids);
#else
    auto all = LoadAccountsFromVaultImpl<SavedAccountT>();
    all.erase(std::remove_if(all.begin(), all.end(),
        [&](const SavedAccountT& a) { return a.account_id == account_id; }), all.end());
    auto p = LinuxConfigDir() / "accounts.tsv";
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return;
    for (const auto& a : all) {
        ofs << detail::SanitizeSingleLine(a.account_id) << '\t'
            << detail::SanitizeSingleLine(a.email) << '\t'
            << detail::SanitizeSingleLine(a.display_name) << '\t'
            << detail::SanitizeSingleLine(a.imap_host) << '\t'
            << a.imap_port << '\t'
            << detail::SanitizeSingleLine(a.smtp_host) << '\t'
            << a.smtp_port << '\t'
            << (a.direct_proxy ? '1' : '0') << '\t'
            << detail::SanitizeSingleLine(a.password) << '\t'
            << a.auth_kind << '\t'
            << a.provider << '\t'
            << detail::SanitizeSingleLine(a.oauth_client_id) << '\t'
            << detail::SanitizeSingleLine(a.oauth_tenant) << '\t'
            << a.token_expires_at_ms << '\t'
            << detail::SanitizeSingleLine(a.access_token) << '\t'
            << detail::SanitizeSingleLine(a.refresh_token) << '\n';
    }
    ofs.close();
    ::chmod(p.c_str(), 0600);
#endif
}

// ============================================================================
// Core Account Upsert + Token Refresh Persistence
// ============================================================================

template <typename SavedAccountT>
bm_status_t UpsertAccountToClient(bm_client_t* client, const SavedAccountT& acc, bm_error_t** out_err = nullptr) {
    if (!client) return BM_ERR_INVALID_ARG;

    bm_account_config_t cfg{};
    cfg.struct_size = sizeof(bm_account_config_t);
    cfg.account_id = acc.account_id.c_str();
    cfg.email = acc.email.c_str();
    cfg.display_name = acc.display_name.empty() ? nullptr : acc.display_name.c_str();
    cfg.provider = static_cast<bm_provider_kind_t>(acc.provider);
    cfg.auth_kind = static_cast<bm_auth_kind_t>(acc.auth_kind);
    cfg.imap.host = acc.imap_host.empty() ? nullptr : acc.imap_host.c_str();
    cfg.imap.port = acc.imap_port;
    cfg.imap.security = (acc.imap_port == 143) ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS;
    cfg.smtp.host = acc.smtp_host.empty() ? nullptr : acc.smtp_host.c_str();
    cfg.smtp.port = acc.smtp_port;
    cfg.smtp.security = (acc.smtp_port == 587) ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS;

    std::string resolved_cid = acc.oauth_client_id;
    std::string resolved_tenant = acc.oauth_tenant;
    bm_oauth_config_t oauth{};

    if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) {
        bm_oauth_provider_t oauth_prov = (acc.provider == BM_PROVIDER_GMAIL)
            ? BM_OAUTH_GMAIL
            : BM_OAUTH_OUTLOOK;

        if (resolved_cid.empty()) {
            char* cid = nullptr;
            char* ten = nullptr;
            if (bm_oauth_resolve_client_id(oauth_prov, &cid, &ten, nullptr) == BM_OK) {
                if (cid) { resolved_cid = cid; bm_string_free(cid); }
                if (ten && resolved_tenant.empty()) { resolved_tenant = ten; }
                if (ten) bm_string_free(ten);
            }
        }
        if (resolved_tenant.empty() && oauth_prov == BM_OAUTH_OUTLOOK) {
            resolved_tenant = "consumers";
        }

        oauth.struct_size = sizeof(bm_oauth_config_t);
        oauth.provider = oauth_prov;
        oauth.client_id = resolved_cid.empty() ? nullptr : resolved_cid.c_str();
        oauth.tenant = resolved_tenant.empty() ? nullptr : resolved_tenant.c_str();
        oauth.proxy.mode = acc.direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;

        cfg.access_token = acc.access_token.empty() ? nullptr : acc.access_token.c_str();
        cfg.refresh_token = acc.refresh_token.empty() ? nullptr : acc.refresh_token.c_str();
        cfg.token_expires_at_ms = acc.token_expires_at_ms;
        cfg.oauth = &oauth;
    } else {
        cfg.password = acc.password.c_str();
    }

    return bm_account_upsert(client, &cfg, out_err);
}

template <typename SavedAccountT>
void PersistRefreshedTokensToVault(const char* account_id, const bm_oauth_tokens_t* new_tokens) {
    if (!account_id || !account_id[0] || !new_tokens) return;
    auto accounts = LoadAccountsFromVaultImpl<SavedAccountT>();
    for (auto& a : accounts) {
        if (a.account_id == account_id) {
            if (new_tokens->access_token && new_tokens->access_token[0]) {
                a.access_token = new_tokens->access_token;
            }
            if (new_tokens->refresh_token && new_tokens->refresh_token[0]) {
                a.refresh_token = new_tokens->refresh_token;
            }
            if (new_tokens->expires_at_ms > 0) {
                a.token_expires_at_ms = new_tokens->expires_at_ms;
            }
            SaveAccountToVaultImpl(a);
            break;
        }
    }
}

// ============================================================================
// Interactive Outlook OAuth 2.0 (RFC 8252 Loopback + PKCE S256)
// ============================================================================

template <typename SavedAccountT>
struct OutlookOAuthResult {
    bool          ok = false;
    SavedAccountT account{};
    std::string   error;
};

template <typename SavedAccountT>
OutlookOAuthResult<SavedAccountT> RunOutlookOAuthSignIn(
    bool direct_proxy,
    const std::string& hint_email = {},
    const std::function<bool(const std::string&)>& browser_launcher = {},
    bm_cancel_token_t* cancel = nullptr,
    uint32_t timeout_ms = 180000)
{
    OutlookOAuthResult<SavedAccountT> res{};

    char* resolved_cid = nullptr;
    char* resolved_tenant = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_oauth_resolve_client_id(BM_OAUTH_OUTLOOK, &resolved_cid, &resolved_tenant, &err);
    if (st != BM_OK || !resolved_cid || !resolved_cid[0]) {
        res.error = (err && err->message) ? err->message : "Outlook OAuth Client ID is not configured.";
        if (err) bm_error_free(err);
        if (resolved_cid) bm_string_free(resolved_cid);
        if (resolved_tenant) bm_string_free(resolved_tenant);
        return res;
    }

    std::string client_id = resolved_cid;
    std::string tenant = (resolved_tenant && resolved_tenant[0]) ? resolved_tenant : "consumers";
    bm_string_free(resolved_cid);
    if (resolved_tenant) bm_string_free(resolved_tenant);

    bm_oauth_config_t cfg{};
    cfg.struct_size = sizeof(bm_oauth_config_t);
    cfg.provider = BM_OAUTH_OUTLOOK;
    cfg.client_id = client_id.c_str();
    cfg.tenant = tenant.c_str();
    cfg.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;

    bm_oauth_loopback_t* loopback = nullptr;
    char* auth_url = nullptr;
    st = bm_oauth_loopback_start(&cfg, 0, &loopback, &auth_url, &err);
    if (st != BM_OK || !loopback || !auth_url) {
        res.error = (err && err->message) ? err->message : "Failed to start local OAuth callback listener.";
        if (err) bm_error_free(err);
        if (auth_url) bm_string_free(auth_url);
        if (loopback) bm_oauth_loopback_free(loopback);
        return res;
    }

    std::string url_str = auth_url;
    bm_string_free(auth_url);

    bool opened = browser_launcher ? browser_launcher(url_str) : OpenSystemBrowser(url_str);
    if (!opened) {
        bm_oauth_loopback_cancel(loopback);
        bm_oauth_loopback_free(loopback);
        res.error = "Failed to open system browser for Microsoft sign-in.";
        return res;
    }

    bm_oauth_tokens_t* tokens = nullptr;
    st = bm_oauth_loopback_finish(loopback, timeout_ms, cancel, &tokens, &err);
    bm_oauth_loopback_free(loopback);

    if (st != BM_OK || !tokens || !tokens->access_token || !tokens->access_token[0]) {
        res.error = (err && err->message) ? err->message : "Microsoft sign-in was cancelled or timed out.";
        if (err) bm_error_free(err);
        if (tokens) bm_oauth_tokens_free(tokens);
        return res;
    }

    std::string email = (tokens->account_email && tokens->account_email[0])
        ? std::string(tokens->account_email)
        : hint_email;
    std::string name = (tokens->account_name && tokens->account_name[0])
        ? std::string(tokens->account_name)
        : std::string();

    if (email.empty()) {
        bm_oauth_tokens_free(tokens);
        res.error = "Signed in, but Microsoft did not return an email address in the ID token. Please enter your Outlook email first and retry.";
        return res;
    }
    if (name.empty()) {
        auto at = email.find('@');
        name = (at != std::string::npos) ? email.substr(0, at) : email;
    }

    SavedAccountT acc{};
    acc.account_id = email;
    acc.email = email;
    acc.display_name = name;
    acc.imap_host = "outlook.office365.com";
    acc.imap_port = 993;
    acc.smtp_host = "smtp.office365.com";
    acc.smtp_port = 587;
    acc.direct_proxy = direct_proxy;
    acc.auth_kind = BM_AUTH_OAUTH2_XOAUTH2;
    acc.provider = BM_PROVIDER_OUTLOOK;
    acc.oauth_client_id = client_id;
    acc.oauth_tenant = tenant;
    acc.access_token = tokens->access_token;
    if (tokens->refresh_token) acc.refresh_token = tokens->refresh_token;
    acc.token_expires_at_ms = tokens->expires_at_ms;

    bm_oauth_tokens_free(tokens);

    res.ok = true;
    res.account = std::move(acc);
    return res;
}

} // namespace BurnMail::UiCommon
