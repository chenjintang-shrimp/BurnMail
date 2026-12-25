#include "CredentialStore.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace BurnMail::Gnome {
namespace {

std::filesystem::path VaultPath() {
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
    return dir / "accounts.tsv";
}

bool SaveAll(const std::vector<SavedAccount>& list) {
    auto p = VaultPath();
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

} // namespace

std::vector<SavedAccount> LoadAccountsFromVault() {
    std::vector<SavedAccount> result;
    std::ifstream ifs(VaultPath());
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
    return result;
}

bool SaveAccountToVault(const SavedAccount& acc) {
    if (acc.account_id.empty() || acc.email.empty()) return false;
    auto all = LoadAccountsFromVault();
    bool updated = false;
    for (auto& ex : all) {
        if (ex.account_id == acc.account_id) { ex = acc; updated = true; break; }
    }
    if (!updated) all.push_back(acc);
    return SaveAll(all);
}

void RemoveAccountFromVault(const std::string& account_id) {
    if (account_id.empty()) return;
    auto all = LoadAccountsFromVault();
    all.erase(std::remove_if(all.begin(), all.end(),
        [&](const SavedAccount& a) { return a.account_id == account_id; }), all.end());
    SaveAll(all);
}

} // namespace BurnMail::Gnome
