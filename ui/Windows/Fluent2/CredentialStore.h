#pragma once

#include <string>

namespace BurnMail::Fluent2 {

struct SavedAccount {
    std::string email;
    std::string password;
    std::string imap_host;
    std::string smtp_host;
    bool direct_proxy = false;
};

// Stores and loads account credentials securely using Windows Credential Manager (WinCred).
bool SaveAccountToVault(const SavedAccount& acc);
bool LoadAccountFromVault(SavedAccount& out_acc);
void ClearAccountFromVault();

} // namespace BurnMail::Fluent2
