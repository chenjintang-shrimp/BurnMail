#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::Fluent1 {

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

// Shares the exact Windows Credential Manager vault with BurnMail Fluent2/Metro/Aero.
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Fluent1
