#include "pch.h"
#include "CredentialStore.h"
#include "../../Common/OAuthVaultHelper.h"

namespace BurnMail::Fluent2 {

bool SaveAccountToVault(const SavedAccount& acc) {
    return BurnMail::UiCommon::SaveAccountToVaultImpl(acc);
}

std::vector<SavedAccount> LoadAccountsFromVault() {
    return BurnMail::UiCommon::LoadAccountsFromVaultImpl<SavedAccount>();
}

void RemoveAccountFromVault(const std::string& account_id) {
    BurnMail::UiCommon::RemoveAccountFromVaultImpl<SavedAccount>(account_id);
}

} // namespace BurnMail::Fluent2
