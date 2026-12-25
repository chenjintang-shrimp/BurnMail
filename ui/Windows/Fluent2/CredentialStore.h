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
    uint16_t    imap_port = 993;
    std::string smtp_host;
    uint16_t    smtp_port = 465;
    bool        direct_proxy = false;

    // OAuth 2.0 (XOAUTH2) fields
    int         auth_kind = 0; // 0 = BM_AUTH_PASSWORD, 1 = BM_AUTH_OAUTH2_XOAUTH2
    int         provider  = 0; // 0 = BM_PROVIDER_IMAP_SMTP, 2 = BM_PROVIDER_OUTLOOK
    std::string oauth_client_id;
    std::string oauth_tenant;
    std::string access_token;
    std::string refresh_token;
    int64_t     token_expires_at_ms = 0;
};

// Stores and loads multiple accounts securely using Windows Credential Manager (WinCred),
// with automatic chunked storage for large OAuth 2.0 tokens.
std::vector<SavedAccount> LoadAccountsFromVault();
bool SaveAccountToVault(const SavedAccount& acc);
void RemoveAccountFromVault(const std::string& account_id);

} // namespace BurnMail::Fluent2
