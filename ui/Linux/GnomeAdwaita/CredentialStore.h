#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::Gnome {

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

// Shares $XDG_CONFIG_HOME/burnmail/accounts.tsv (0600) with BurnMail Linux QtBreeze.
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Gnome
