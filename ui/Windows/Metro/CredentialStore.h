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

    // OAuth 2.0 (XOAUTH2) fields
    int         auth_kind = 0;
    int         provider  = 0;
    std::string oauth_client_id;
    std::string oauth_tenant;
    std::string access_token;
    std::string refresh_token;
    int64_t     token_expires_at_ms = 0;
};

// Shares the same Windows Credential Manager vault entries as BurnMail Fluent 2 / Fluent 1 / Aero.
bool SaveAccountToVault(const SavedAccount& acc);
std::vector<SavedAccount> LoadAccountsFromVault();
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Metro
