#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::Fluent2 {

struct SavedAccount {
    std::string account_id;
    std::string email;
    std::string display_name;
    std::string password;
    std::string imap_host;
    uint16_t imap_port = 993;
    std::string smtp_host;
    uint16_t smtp_port = 465;
    bool direct_proxy = false;
};

// Stores and loads multiple accounts securely using Windows Credential Manager (WinCred).
// Automatically migrates the legacy single-account entry on first load.
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Fluent2
