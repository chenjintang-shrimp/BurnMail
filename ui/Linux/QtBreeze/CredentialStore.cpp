#include "CredentialStore.h"

#include <algorithm>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincred.h>
#else
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#endif

namespace BurnMail::QtBreeze {
namespace {

#ifdef _WIN32
constexpr wchar_t kLegacyTargetName[] = L"BurnMail.Fluent2.PrimaryAccount";
constexpr wchar_t kIndexTargetName[]  = L"BurnMail.Fluent2.AccountsIndex";
constexpr wchar_t kAccountPrefix[]    = L"BurnMail.Fluent2.Account.";

std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string WToUtf8(const wchar_t* s) {
    if (!s || s[0] == L'\0') return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), len, nullptr, nullptr);
    return out;
}

bool WriteRawCred(const std::wstring& target, const std::wstring& user, const std::string& blob) {
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(target.c_str());
    cred.UserName = const_cast<LPWSTR>(user.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(blob.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&cred, 0) != FALSE;
}

bool ReadRawCred(const std::wstring& target, std::string& out_user, std::string& out_blob) {
    PCREDENTIALW pcred = nullptr;
    if (!CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &pcred) || !pcred) return false;
    out_user = WToUtf8(pcred->UserName);
    if (pcred->CredentialBlob && pcred->CredentialBlobSize > 0) {
        out_blob.assign(reinterpret_cast<const char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
    } else {
        out_blob.clear();
    }
    CredFree(pcred);
    return true;
}

std::vector<std::string> ReadAccountIds() {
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

bool WriteAccountIds(const std::vector<std::string>& ids) {
    std::string blob;
    for (const auto& id : ids) blob += id + "\n";
    return WriteRawCred(kIndexTargetName, L"burnmail", blob);
}

bool LoadSingleAccount(const std::string& account_id, SavedAccount& out) {
    std::string user, blob;
    if (!ReadRawCred(std::wstring(kAccountPrefix) + Utf8ToW(account_id), user, blob)) return false;
    std::istringstream iss(blob);
    std::string imap_port_s, smtp_port_s, direct_s;
    out.account_id = account_id;
    out.email = user;
    if (!std::getline(iss, out.display_name)) return false;
    if (!std::getline(iss, out.imap_host)) return false;
    if (!std::getline(iss, imap_port_s)) return false;
    if (!std::getline(iss, out.smtp_host)) return false;
    if (!std::getline(iss, smtp_port_s)) return false;
    if (!std::getline(iss, direct_s)) return false;
    std::getline(iss, out.password);

    try { out.imap_port = static_cast<uint16_t>(std::stoi(imap_port_s)); } catch (...) { out.imap_port = 993; }
    try { out.smtp_port = static_cast<uint16_t>(std::stoi(smtp_port_s)); } catch (...) { out.smtp_port = 465; }
    out.direct_proxy = (direct_s == "1");
    return !out.email.empty() && !out.imap_host.empty();
}
#else
std::filesystem::path LinuxVaultPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0]) base = xdg;
    else {
        const char* home = std::getenv("HOME");
        base = std::filesystem::path(home ? home : ".") / ".config";
    }
    std::filesystem::path dir = base / "burnmail";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / "accounts.tsv";
}

bool SaveAllLinux(const std::vector<SavedAccount>& list) {
    auto p = LinuxVaultPath();
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return false;
    for (const auto& a : list) {
        ofs << a.account_id << '\t' << a.email << '\t' << a.display_name << '\t'
            << a.imap_host << '\t' << a.imap_port << '\t'
            << a.smtp_host << '\t' << a.smtp_port << '\t'
            << (a.direct_proxy ? '1' : '0') << '\t' << a.password << '\n';
    }
    ofs.close();
    ::chmod(p.c_str(), 0600);
    return true;
}
#endif

} // namespace

bool SaveAccountToVault(const SavedAccount& acc) {
    if (acc.account_id.empty() || acc.email.empty()) return false;
#ifdef _WIN32
    std::string blob = acc.display_name + "\n"
        + acc.imap_host + "\n"
        + std::to_string(acc.imap_port) + "\n"
        + acc.smtp_host + "\n"
        + std::to_string(acc.smtp_port) + "\n"
        + (acc.direct_proxy ? "1" : "0") + "\n"
        + acc.password;

    std::wstring target = std::wstring(kAccountPrefix) + Utf8ToW(acc.account_id);
    if (!WriteRawCred(target, Utf8ToW(acc.email), blob)) return false;

    auto ids = ReadAccountIds();
    if (std::find(ids.begin(), ids.end(), acc.account_id) == ids.end()) {
        ids.push_back(acc.account_id);
        WriteAccountIds(ids);
    }
    return true;
#else
    auto all = LoadAccountsFromVault();
    bool updated = false;
    for (auto& ex : all) {
        if (ex.account_id == acc.account_id) { ex = acc; updated = true; break; }
    }
    if (!updated) all.push_back(acc);
    return SaveAllLinux(all);
#endif
}

std::vector<SavedAccount> LoadAccountsFromVault() {
    std::vector<SavedAccount> result;
#ifdef _WIN32
    auto ids = ReadAccountIds();
    for (const auto& id : ids) {
        SavedAccount acc;
        if (LoadSingleAccount(id, acc)) result.push_back(std::move(acc));
    }
    if (result.empty()) {
        std::string user, blob;
        if (ReadRawCred(kLegacyTargetName, user, blob)) {
            std::istringstream iss(blob);
            SavedAccount legacy;
            legacy.account_id = user;
            legacy.email = user;
            std::string direct_s;
            if (std::getline(iss, legacy.imap_host)
                && std::getline(iss, legacy.smtp_host)
                && std::getline(iss, direct_s)) {
                std::getline(iss, legacy.password);
                legacy.direct_proxy = (direct_s == "1");
                if (!legacy.email.empty() && !legacy.imap_host.empty()) {
                    SaveAccountToVault(legacy);
                    CredDeleteW(kLegacyTargetName, CRED_TYPE_GENERIC, 0);
                    result.push_back(std::move(legacy));
                }
            }
        }
    }
#else
    std::ifstream ifs(LinuxVaultPath());
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        std::istringstream iss(line);
        SavedAccount a;
        std::string ip, sp, dp;
        if (!std::getline(iss, a.account_id, '\t')) continue;
        if (!std::getline(iss, a.email, '\t')) continue;
        if (!std::getline(iss, a.display_name, '\t')) continue;
        if (!std::getline(iss, a.imap_host, '\t')) continue;
        if (!std::getline(iss, ip, '\t')) continue;
        if (!std::getline(iss, a.smtp_host, '\t')) continue;
        if (!std::getline(iss, sp, '\t')) continue;
        if (!std::getline(iss, dp, '\t')) continue;
        std::getline(iss, a.password);
        try { a.imap_port = static_cast<uint16_t>(std::stoi(ip)); } catch (...) { a.imap_port = 993; }
        try { a.smtp_port = static_cast<uint16_t>(std::stoi(sp)); } catch (...) { a.smtp_port = 465; }
        a.direct_proxy = (dp == "1");
        if (!a.email.empty() && !a.imap_host.empty()) result.push_back(std::move(a));
    }
#endif
    return result;
}

void RemoveAccountFromVault(const std::string& account_id) {
    if (account_id.empty()) return;
#ifdef _WIN32
    std::wstring target = std::wstring(kAccountPrefix) + Utf8ToW(account_id);
    CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0);
    auto ids = ReadAccountIds();
    ids.erase(std::remove(ids.begin(), ids.end(), account_id), ids.end());
    WriteAccountIds(ids);
#else
    auto all = LoadAccountsFromVault();
    all.erase(std::remove_if(all.begin(), all.end(),
        [&](const SavedAccount& a) { return a.account_id == account_id; }), all.end());
    SaveAllLinux(all);
#endif
}

} // namespace BurnMail::QtBreeze
