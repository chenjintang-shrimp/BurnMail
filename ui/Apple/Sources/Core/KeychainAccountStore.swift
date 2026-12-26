import Foundation
import Security

/// Persists account metadata & UI preferences in UserDefaults while keeping
/// passwords and OAuth2 tokens strictly inside Apple Keychain Services.
public final class KeychainAccountStore {
    public static let shared = KeychainAccountStore()

    private let serviceName = "top.lincube.burnmail.apple.credentials"
    private let accountsKey = "burnmail.accounts.v1"
    private let settingsKey = "burnmail.settings.v1"
    private let defaults = UserDefaults.standard

    private init() {}

    // MARK: - Settings

    public func loadSettings() -> AppSettings {
        guard let data = defaults.data(forKey: settingsKey),
              let decoded = try? JSONDecoder().decode(AppSettings.self, from: data) else {
            return AppSettings()
        }
        return decoded
    }

    public func saveSettings(_ settings: AppSettings) {
        if let data = try? JSONEncoder().encode(settings) {
            defaults.set(data, forKey: settingsKey)
        }
    }

    // MARK: - Accounts + Keychain Secrets

    private struct SecretBundle: Codable {
        var password: String
        var accessToken: String
        var refreshToken: String
    }

    public func loadAccounts() -> [MailAccount] {
        guard let data = defaults.data(forKey: accountsKey),
              var decoded = try? JSONDecoder().decode([MailAccount].self, from: data) else {
            return []
        }
        for idx in decoded.indices {
            if let secrets = readSecrets(for: decoded[idx].id) {
                decoded[idx].password = secrets.password
                decoded[idx].accessToken = secrets.accessToken
                decoded[idx].refreshToken = secrets.refreshToken
            }
        }
        return decoded
    }

    public func saveAccounts(_ accounts: [MailAccount]) {
        if let data = try? JSONEncoder().encode(accounts) {
            defaults.set(data, forKey: accountsKey)
        }
        for account in accounts {
            let bundle = SecretBundle(
                password: account.password,
                accessToken: account.accessToken,
                refreshToken: account.refreshToken
            )
            writeSecrets(bundle, for: account.id)
        }
    }

    public func deleteSecrets(for accountId: String) {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: serviceName,
            kSecAttrAccount as String: accountId
        ]
        SecItemDelete(query as CFDictionary)
    }

    private func writeSecrets(_ bundle: SecretBundle, for accountId: String) {
        guard let data = try? JSONEncoder().encode(bundle) else { return }
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: serviceName,
            kSecAttrAccount as String: accountId
        ]
        SecItemDelete(query as CFDictionary)

        var insertQuery = query
        insertQuery[kSecValueData as String] = data
        insertQuery[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlock
        SecItemAdd(insertQuery as CFDictionary, nil)
    }

    private func readSecrets(for accountId: String) -> SecretBundle? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: serviceName,
            kSecAttrAccount as String: accountId,
            kSecReturnData as String: kCFBooleanTrue as Any,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var result: AnyObject?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        guard status == errSecSuccess, let data = result as? Data else {
            return nil
        }
        return try? JSONDecoder().decode(SecretBundle.self, from: data)
    }
}
