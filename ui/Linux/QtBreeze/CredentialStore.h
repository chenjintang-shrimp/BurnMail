#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::QtBreeze {

struct SavedAccount {
    std::string account_id;
    std::string email;
    std::string display_name;
    std::string password;
    std::string imap_host;
    uint16_t    imap_port = 993;
    std::string smtp_host;
    uint16_t    smtp_port = 465;
    bool        direct_proxy = false;
};

// Windows: shares the exact Windows Credential Manager vault with BurnMail Fluent/Metro/Aero.
// Linux: stores in $XDG_CONFIG_HOME/burnmail/accounts.dat (chmod 0600).
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::QtBreeze
