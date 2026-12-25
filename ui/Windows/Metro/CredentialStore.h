#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::Metro {

struct SavedAccount {
    std::string account_id;
    std::string email;
    std::string display_name;
    std::string imap_host;
    uint16_t    imap_port = 993;
    std::string smtp_host;
    uint16_t    smtp_port = 465;
    std::string password;
    bool        direct_proxy = false;
};

// Shares the same Windows Credential Manager vault entries as BurnMail Fluent 2
// so accounts added in either UI appear seamlessly in both!
bool SaveAccountToVault(const SavedAccount& acc);
std::vector<SavedAccount> LoadAccountsFromVault();
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Metro
