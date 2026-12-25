#include "pch.h"
#include "CredentialStore.h"

#include <wincred.h>

#include <sstream>

namespace BurnMail::Fluent2 {
namespace {

constexpr wchar_t kCredTargetName[] = L"BurnMail.Fluent2.PrimaryAccount";

std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string WToUtf8(const wchar_t* s) {
    if (!s || s[0] == L'\0') return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

bool SaveAccountToVault(const SavedAccount& acc) {
    // Store non-secret routing metadata alongside password in encrypted CredentialBlob
    std::string blob = acc.imap_host + "\n" + acc.smtp_host + "\n" + (acc.direct_proxy ? "1" : "0") + "\n" + acc.password;
    std::wstring user = Utf8ToW(acc.email);

    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(kCredTargetName);
    cred.UserName = const_cast<LPWSTR>(user.c_str());
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(blob.data());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;

    return CredWriteW(&cred, 0) != FALSE;
}

bool LoadAccountFromVault(SavedAccount& out_acc) {
    PCREDENTIALW pcred = nullptr;
    if (!CredReadW(kCredTargetName, CRED_TYPE_GENERIC, 0, &pcred) || !pcred) {
        return false;
    }

    out_acc.email = WToUtf8(pcred->UserName);
    std::string blob;
    if (pcred->CredentialBlob && pcred->CredentialBlobSize > 0) {
        blob.assign(reinterpret_cast<const char*>(pcred->CredentialBlob), pcred->CredentialBlobSize);
    }
    CredFree(pcred);

    std::istringstream iss(blob);
    std::string direct_str;
    if (!std::getline(iss, out_acc.imap_host)) return false;
    if (!std::getline(iss, out_acc.smtp_host)) return false;
    if (!std::getline(iss, direct_str)) return false;
    std::getline(iss, out_acc.password);
    out_acc.direct_proxy = (direct_str == "1");
    return !out_acc.email.empty() && !out_acc.imap_host.empty();
}

void ClearAccountFromVault() {
    CredDeleteW(kCredTargetName, CRED_TYPE_GENERIC, 0);
}

} // namespace BurnMail::Fluent2
