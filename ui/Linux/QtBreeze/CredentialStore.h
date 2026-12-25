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

    // OAuth 2.0 (XOAUTH2) fields
    int         auth_kind = 0;
    int         provider  = 0;
    std::string oauth_client_id;
    std::string oauth_tenant;
    std::string access_token;
    std::string refresh_token;
    int64_t     token_expires_at_ms = 0;
};

// Windows: shares the exact Windows Credential Manager vault with BurnMail Fluent/Metro/Aero.
// Linux: stores in $XDG_CONFIG_HOME/burnmail/accounts.tsv (chmod 0600).
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::QtBreeze
