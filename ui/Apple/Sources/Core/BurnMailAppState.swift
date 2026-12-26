import Combine
import Foundation
import SwiftUI
import UserNotifications
#if os(macOS)
import AppKit
#else
import UIKit
#endif

public enum ActiveSheet: Identifiable, Equatable {
    case compose(draft: LocalDraftItem?, replyTo: MailMessageDetail?)
    case settings
    case addAccount
    case configSyncExport
    case configSyncImport(initialUri: String?)

    public var id: String {
        switch self {
        case .compose(let d, let r): return "compose-\(d?.id ?? "new")-\(r?.summary.uid ?? "")"
        case .settings: return "settings"
        case .addAccount: return "addAccount"
        case .configSyncExport: return "syncExport"
        case .configSyncImport(let u): return "syncImport-\(u ?? "")"
        }
    }
}

@MainActor
public final class BurnMailAppState: ObservableObject {
    @Published public var settings: AppSettings
    @Published public var accounts: [MailAccount]
    @Published public var foldersByAccount: [String: [MailFolder]] = [:]
    @Published public var destination: SidebarDestination = .allInboxes
    @Published public var filter: MessageFilter = .all
    @Published public var searchText: String = ""
    @Published public var messages: [MailMessageSummary] = []
    @Published public var localDrafts: [LocalDraftItem] = []
    @Published public var selectedMessage: MailMessageSummary?
    @Published public var selectedDetail: MailMessageDetail?
    @Published public var isSyncing: Bool = false
    @Published public var isLoadingDetail: Bool = false
    @Published public var statusBanner: String?
    @Published public var errorBanner: String?
    @Published public var activeSheet: ActiveSheet?
    @Published public var isDemoMode: Bool = false

    // Multi-part offline QR import accumulator
    @Published public var pendingQrFrames: [Int: String] = [:]
    @Published public var pendingQrTotal: Int = 0
    @Published public var pendingQrId: String = ""
    @Published public var pendingQrEncrypted: Bool = false

    public private(set) var core: BurnMailCoreBridge?
    private var refreshTimer: Timer?
    private var demoDetails: [String: MailMessageDetail] = [:]

    public init() {
        let store = KeychainAccountStore.shared
        var loadedSettings = store.loadSettings()
        let loadedAccounts = store.loadAccounts()

        // Parse optional CLI/launch arguments for automated showcase & testing:
        // --era=liquidglass | --era=sonoma | --theme=light|dark | --demo | --screen=inbox|reader|compose|settings|qr
        let args = ProcessInfo.processInfo.arguments
        for arg in args {
            if arg == "--era=liquidglass" { loadedSettings.era = .liquidGlass }
            if arg == "--era=sonoma" || arg == "--era=ios18" { loadedSettings.era = .classic18Sonoma }
            if arg == "--theme=light" { loadedSettings.themeMode = .light }
            if arg == "--theme=dark" { loadedSettings.themeMode = .dark }
            if arg == "--accent=blue" { loadedSettings.accent = .appleBlue }
            if arg == "--accent=flame" { loadedSettings.accent = .flame }
        }

        self.settings = loadedSettings
        self.accounts = loadedAccounts
        self.isDemoMode = args.contains("--demo")

        initCore()
        applyAppIcon(for: settings.era)

        if isDemoMode {
            populateDemoData(args: args)
        } else {
            registerAllAccountsInCore()
            reloadLocalDrafts()
            reloadMessages()
            if !accounts.isEmpty {
                startWatchesIfEnabled()
                scheduleAutoRefresh()
            }
        }
    }

    // MARK: - Core Initialization

    private func initCore() {
        let fm = FileManager.default
        let appSupport = (try? fm.url(for: .applicationSupportDirectory, in: .userDomainMask, appropriateFor: nil, create: true))
            ?? fm.temporaryDirectory
        let dir = appSupport.appendingPathComponent("BurnMail", isDirectory: true)
        try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        let dbPath = isDemoMode ? ":memory:" : dir.appendingPathComponent("burnmail.sqlite3").path

        do {
            self.core = try BurnMailCoreBridge(dbPath: dbPath) { [weak self] accId, access, refresh, expires in
                Task { @MainActor in
                    self?.handleTokenRefreshed(accountId: accId, accessToken: access, refreshToken: refresh, expiresAtMs: expires)
                }
            }
        } catch {
            self.errorBanner = "Core init failed: \(error.localizedDescription)"
        }
    }

    private func handleTokenRefreshed(accountId: String, accessToken: String, refreshToken: String, expiresAtMs: Int64) {
        guard let idx = accounts.firstIndex(where: { $0.id == accountId }) else { return }
        accounts[idx].accessToken = accessToken
        if !refreshToken.isEmpty {
            accounts[idx].refreshToken = refreshToken
        }
        accounts[idx].tokenExpiresAtMs = expiresAtMs
        KeychainAccountStore.shared.saveAccounts(accounts)
    }

    // MARK: - Settings & Era Switching

    public func updateSettings(_ mutate: (inout AppSettings) -> Void) {
        let prevEra = settings.era
        let prevInterval = settings.autoRefreshMinutes
        mutate(&settings)
        KeychainAccountStore.shared.saveSettings(settings)
        if settings.era != prevEra {
            applyAppIcon(for: settings.era)
            showStatus("Switched to \(settings.era.title) (\(settings.era.subtitle))")
        }
        if settings.autoRefreshMinutes != prevInterval {
            scheduleAutoRefresh()
        }
        if settings.notificationsEnabled {
            requestNotificationPermission()
        }
    }

    public func applyAppIcon(for era: AppleDesignEra) {
        #if os(macOS)
        if let img = NSImage(named: era.iconAssetName) {
            NSApp.applicationIconImage = img
        }
        #else
        guard UIApplication.shared.supportsAlternateIcons else { return }
        let target = era.alternateAppIconName
        if UIApplication.shared.alternateIconName != target {
            UIApplication.shared.setAlternateIconName(target) { _ in }
        }
        #endif
    }

    public func requestNotificationPermission() {
        UNUserNotificationCenter.current().requestAuthorization(options: [.alert, .sound, .badge]) { _, _ in }
    }

    private func postNewMailNotification(subject: String, sender: String) {
        guard settings.notificationsEnabled else { return }
        let content = UNMutableNotificationContent()
        content.title = sender.isEmpty ? "New Mail" : sender
        content.body = subject.isEmpty ? "(No Subject)" : subject
        content.sound = .default
        let req = UNNotificationRequest(identifier: UUID().uuidString, content: content, trigger: nil)
        UNUserNotificationCenter.current().add(req)
    }

    // MARK: - Accounts

    private func registerAllAccountsInCore() {
        guard let core else { return }
        for acc in accounts {
            try? core.upsertAccount(acc)
            if let cachedFolders = try? core.listFolders(accountId: acc.id, refreshRemote: false), !cachedFolders.isEmpty {
                foldersByAccount[acc.id] = cachedFolders
            }
        }
    }

    public func addOrUpdateAccount(_ account: MailAccount, testAndSync: Bool = true) {
        if let idx = accounts.firstIndex(where: { $0.id == account.id || $0.email.lowercased() == account.email.lowercased() }) {
            accounts[idx] = account
        } else {
            accounts.append(account)
        }
        KeychainAccountStore.shared.saveAccounts(accounts)
        do {
            try core?.upsertAccount(account)
            if testAndSync {
                syncAllAccounts()
            }
        } catch {
            errorBanner = error.localizedDescription
        }
    }

    public func removeAccount(_ account: MailAccount) {
        accounts.removeAll { $0.id == account.id }
        foldersByAccount.removeValue(forKey: account.id)
        KeychainAccountStore.shared.deleteSecrets(for: account.id)
        KeychainAccountStore.shared.saveAccounts(accounts)
        try? core?.removeAccount(account.id)
        reloadMessages()
    }

    // MARK: - Sync & Watch

    public func syncAllAccounts() {
        if isDemoMode {
            showStatus("Demo inbox is up to date")
            return
        }
        guard let core, !accounts.isEmpty else { return }
        isSyncing = true
        let snapshot = accounts
        Task.detached { [weak self] in
            var newFolders: [String: [MailFolder]] = [:]
            var lastError: String?
            for acc in snapshot {
                do {
                    let folders = try core.listFolders(accountId: acc.id, refreshRemote: true)
                    newFolders[acc.id] = folders
                    let inboxId = folders.first(where: { $0.role == .inbox })?.folderId ?? "INBOX"
                    try core.syncFolder(accountId: acc.id, folderId: inboxId, maxInitialFetch: 80)
                } catch {
                    lastError = "\(acc.email): \(error.localizedDescription)"
                }
            }
            await MainActor.run {
                guard let self else { return }
                self.isSyncing = false
                for (k, v) in newFolders { self.foldersByAccount[k] = v }
                if let err = lastError {
                    self.errorBanner = err
                } else {
                    self.showStatus("Synced \(snapshot.count) account\(snapshot.count == 1 ? "" : "s")")
                }
                self.reloadMessages()
                self.startWatchesIfEnabled()
            }
        }
    }

    private func startWatchesIfEnabled() {
        guard settings.imapIdleEnabled, let core, !isDemoMode else { return }
        for acc in accounts {
            let inboxId = foldersByAccount[acc.id]?.first(where: { $0.role == .inbox })?.folderId ?? "INBOX"
            core.startWatch(accountId: acc.id, folderId: inboxId) { [weak self] accountId, folderId, kind in
                if kind == 0 { // BM_WATCH_NEW_MAIL
                    Task { @MainActor in
                        self?.syncSingleFolder(accountId: accountId, folderId: folderId, notifyNew: true)
                    }
                }
            }
        }
    }

    private func syncSingleFolder(accountId: String, folderId: String, notifyNew: Bool) {
        guard let core else { return }
        let oldIds = Set(messages.map(\.id))
        Task.detached { [weak self] in
            try? core.syncFolder(accountId: accountId, folderId: folderId, maxInitialFetch: 40)
            await MainActor.run {
                guard let self else { return }
                self.reloadMessages()
                if notifyNew, let newest = self.messages.first(where: { !oldIds.contains($0.id) && !$0.isRead }) {
                    self.postNewMailNotification(subject: newest.subject, sender: newest.from.shortName)
                }
            }
        }
    }

    private func scheduleAutoRefresh() {
        refreshTimer?.invalidate()
        guard settings.autoRefreshMinutes > 0, !isDemoMode else { return }
        let interval = TimeInterval(settings.autoRefreshMinutes * 60)
        refreshTimer = Timer.scheduledTimer(withTimeInterval: interval, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.syncAllAccounts() }
        }
    }

    // MARK: - Queries & Selection

    public var filteredMessages: [MailMessageSummary] {
        messages.filter { msg in
            let matchesFilter: Bool
            switch filter {
            case .all: matchesFilter = true
            case .unread: matchesFilter = !msg.isRead
            case .flagged: matchesFilter = msg.isFlagged
            }
            guard matchesFilter else { return false }
            if searchText.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
                return true
            }
            let q = searchText.lowercased()
            return msg.subject.lowercased().contains(q)
                || msg.from.formatted.lowercased().contains(q)
                || msg.snippet.lowercased().contains(q)
        }
    }

    public func reloadMessages() {
        if isDemoMode { return }
        guard let core else { return }
        do {
            switch destination {
            case .allInboxes:
                messages = try core.queryUnifiedInbox(search: searchText)
            case .localDrafts:
                reloadLocalDrafts()
            case .folder(let accId, let folderId, _):
                messages = try core.queryMessages(accountId: accId, folderId: folderId, search: searchText)
            }
        } catch {
            errorBanner = error.localizedDescription
        }
    }

    public func selectMessage(_ summary: MailMessageSummary) {
        selectedMessage = summary
        if isDemoMode {
            selectedDetail = demoDetails[summary.id]
            if !summary.isRead, let idx = messages.firstIndex(where: { $0.id == summary.id }) {
                messages[idx].flags |= 1
            }
            return
        }
        guard let core else { return }
        isLoadingDetail = true
        Task.detached { [weak self] in
            do {
                let detail = try core.fetchMessage(accountId: summary.accountId, folderId: summary.folderId, uid: summary.uid)
                if !summary.isRead {
                    try? core.setFlags(accountId: summary.accountId, folderId: summary.folderId, uid: summary.uid, addFlags: 1, removeFlags: 0)
                }
                await MainActor.run {
                    guard let self else { return }
                    self.selectedDetail = detail
                    self.isLoadingDetail = false
                    if let idx = self.messages.firstIndex(where: { $0.id == summary.id }) {
                        self.messages[idx].flags |= 1
                    }
                }
            } catch {
                await MainActor.run {
                    self?.isLoadingDetail = false
                    self?.errorBanner = error.localizedDescription
                }
            }
        }
    }

    public func toggleFlag(_ summary: MailMessageSummary) {
        let newFlagged = !summary.isFlagged
        if let idx = messages.firstIndex(where: { $0.id == summary.id }) {
            if newFlagged { messages[idx].flags |= 2 } else { messages[idx].flags &= ~2 }
        }
        if isDemoMode { return }
        guard let core else { return }
        Task.detached {
            try? core.setFlags(
                accountId: summary.accountId,
                folderId: summary.folderId,
                uid: summary.uid,
                addFlags: newFlagged ? 2 : 0,
                removeFlags: newFlagged ? 0 : 2
            )
        }
    }

    public func toggleRead(_ summary: MailMessageSummary) {
        let newRead = !summary.isRead
        if let idx = messages.firstIndex(where: { $0.id == summary.id }) {
            if newRead { messages[idx].flags |= 1 } else { messages[idx].flags &= ~1 }
        }
        if isDemoMode { return }
        guard let core else { return }
        Task.detached {
            try? core.setFlags(
                accountId: summary.accountId,
                folderId: summary.folderId,
                uid: summary.uid,
                addFlags: newRead ? 1 : 0,
                removeFlags: newRead ? 0 : 1
            )
        }
    }

    // MARK: - Local Drafts

    public func reloadLocalDrafts() {
        guard let core else { return }
        if let list = try? core.listLocalDrafts() {
            localDrafts = list
        }
    }

    public func saveDraft(_ draft: LocalDraftItem) {
        guard let core else { return }
        do {
            _ = try core.saveLocalDraft(draft)
            reloadLocalDrafts()
            showStatus("Saved offline draft")
        } catch {
            errorBanner = error.localizedDescription
        }
    }

    public func deleteDraft(_ draft: LocalDraftItem) {
        guard let core else { return }
        try? core.deleteLocalDraft(id: draft.id)
        reloadLocalDrafts()
    }

    // MARK: - Config Sync Export / Import (`burnmail://`)

    public func buildExportPayloadJson() -> String {
        // Use the cross-platform compact BurnMail schema (byte-compatible with Windows, Linux & Android)
        var accArr: [[String: Any]] = []
        for a in accounts {
            var item: [String: Any] = [
                "id": a.id,
                "em": a.email
            ]
            if !a.displayName.isEmpty { item["dn"] = a.displayName }
            let prCode: Int = {
                switch a.provider {
                case .imapSmtp: return 0
                case .gmail: return 1
                case .outlook: return 2
                }
            }()
            if prCode != 0 { item["pr"] = prCode }
            let akCode: Int = (a.authKind == .oauth2) ? 1 : 0
            if akCode != 0 { item["ak"] = akCode }
            if !a.password.isEmpty { item["pw"] = a.password }
            if !a.refreshToken.isEmpty {
                item["rt"] = a.refreshToken
            } else if !a.accessToken.isEmpty {
                item["at"] = a.accessToken
                if a.tokenExpiresAtMs > 0 { item["te"] = a.tokenExpiresAtMs }
            }
            if !a.oauthClientId.isEmpty { item["ci"] = a.oauthClientId }
            if !a.oauthTenant.isEmpty && a.oauthTenant != "consumers" { item["tn"] = a.oauthTenant }
            if !a.imapHost.isEmpty { item["ih"] = a.imapHost }
            if a.imapPort > 0 && a.imapPort != 993 { item["ip"] = a.imapPort }
            if !a.smtpHost.isEmpty { item["sh"] = a.smtpHost }
            if a.smtpPort > 0 && a.smtpPort != 465 { item["sp"] = a.smtpPort }
            accArr.append(item)
        }
        let root: [String: Any] = [
            "v": 1,
            "c": true,
            "s": [
                "ar": settings.autoRefreshMinutes
            ],
            "a": accArr
        ]
        guard let data = try? JSONSerialization.data(withJSONObject: root, options: [.sortedKeys]),
              let str = String(data: data, encoding: .utf8) else {
            return "{\"v\":1,\"c\":true,\"a\":[]}"
        }
        return str
    }

    public func applyImportedPayloadJson(_ jsonText: String) throws -> Int {
        guard let data = jsonText.data(using: .utf8),
              let obj = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            throw BurnMailCoreError.nativeError(code: -1, message: "Invalid JSON payload")
        }

        // Settings: support both compact ("s": {"ar": ...}) and long ("auto_refresh_minutes") keys
        if let mins = obj["auto_refresh_minutes"] as? Int {
            updateSettings { $0.autoRefreshMinutes = mins }
        } else if let sObj = obj["s"] as? [String: Any], let mins = sObj["ar"] as? Int {
            updateSettings { $0.autoRefreshMinutes = mins }
        }

        // Accounts: support both compact ("a") and long ("accounts") arrays
        let rawList: [[String: Any]] = (obj["a"] as? [[String: Any]])
            ?? (obj["accounts"] as? [[String: Any]])
            ?? []

        func strVal(_ d: [String: Any], _ keys: String...) -> String {
            for k in keys {
                if let v = d[k] as? String, !v.isEmpty { return v }
            }
            return ""
        }
        func intVal(_ d: [String: Any], default def: Int, _ keys: String...) -> Int {
            for k in keys {
                if let v = d[k] as? Int { return v }
                if let n = d[k] as? NSNumber { return n.intValue }
            }
            return def
        }
        func int64Val(_ d: [String: Any], default def: Int64, _ keys: String...) -> Int64 {
            for k in keys {
                if let v = d[k] as? Int64 { return v }
                if let n = d[k] as? NSNumber { return n.int64Value }
            }
            return def
        }

        var parsedAccounts: [MailAccount] = []
        for item in rawList {
            let email = strVal(item, "em", "email")
            guard !email.isEmpty else { continue }

            let provider: MailProviderKind = {
                if let pInt = item["pr"] as? Int ?? (item["pr"] as? NSNumber)?.intValue {
                    switch pInt {
                    case 1: return .gmail
                    case 2: return .outlook
                    default: return .imapSmtp
                    }
                }
                if let pStr = item["provider"] as? String, let parsed = MailProviderKind(rawValue: pStr) {
                    return parsed
                }
                let lower = email.lowercased()
                if lower.hasSuffix("@outlook.com") || lower.hasSuffix("@hotmail.com") || lower.hasSuffix("@live.com") {
                    return .outlook
                }
                if lower.hasSuffix("@gmail.com") || lower.hasSuffix("@googlemail.com") {
                    return .gmail
                }
                return .imapSmtp
            }()

            let authKind: MailAuthKind = {
                if let aInt = item["ak"] as? Int ?? (item["ak"] as? NSNumber)?.intValue {
                    return (aInt == 1) ? .oauth2 : .password
                }
                if let aStr = item["auth_kind"] as? String, let parsed = MailAuthKind(rawValue: aStr) {
                    return parsed
                }
                if !strVal(item, "rt", "refresh_token", "at", "access_token").isEmpty {
                    return .oauth2
                }
                return .password
            }()

            var imapHost = strVal(item, "ih", "imap_host")
            var imapPort = intVal(item, default: 993, "ip", "imap_port")
            var smtpHost = strVal(item, "sh", "smtp_host")
            var smtpPort = intVal(item, default: 465, "sp", "smtp_port")

            if imapHost.isEmpty {
                switch provider {
                case .outlook: imapHost = "outlook.office365.com"; imapPort = 993
                case .gmail:   imapHost = "imap.gmail.com"; imapPort = 993
                case .imapSmtp: break
                }
            }
            if smtpHost.isEmpty {
                switch provider {
                case .outlook: smtpHost = "smtp.office365.com"; smtpPort = 587
                case .gmail:   smtpHost = "smtp.gmail.com"; smtpPort = 465
                case .imapSmtp: smtpHost = imapHost
                }
            }

            let accId = strVal(item, "id", "account_id")
            let acc = MailAccount(
                id: accId.isEmpty ? email : accId,
                email: email,
                displayName: strVal(item, "dn", "display_name"),
                provider: provider,
                authKind: authKind,
                imapHost: imapHost,
                imapPort: imapPort,
                imapSecurity: (imapPort == 143) ? .startTls : .implicitTls,
                smtpHost: smtpHost,
                smtpPort: smtpPort,
                smtpSecurity: (smtpPort == 587) ? .startTls : .implicitTls,
                username: strVal(item, "username").isEmpty ? email : strVal(item, "username"),
                oauthTenant: strVal(item, "tn", "oauth_tenant").isEmpty ? "consumers" : strVal(item, "tn", "oauth_tenant"),
                oauthClientId: strVal(item, "ci", "oauth_client_id"),
                tokenExpiresAtMs: int64Val(item, default: 0, "te", "token_expires_at_ms"),
                password: strVal(item, "pw", "password"),
                accessToken: strVal(item, "at", "access_token"),
                refreshToken: strVal(item, "rt", "refresh_token")
            )
            parsedAccounts.append(acc)
        }

        if !parsedAccounts.isEmpty && isDemoMode {
            isDemoMode = false
            accounts.removeAll()
            foldersByAccount.removeAll()
            messages.removeAll()
            selectedMessage = nil
            selectedDetail = nil
            KeychainAccountStore.shared.saveAccounts([])
        }

        var hasAnyCredentials = false
        for var acc in parsedAccounts {
            if let existing = accounts.first(where: { $0.id == acc.id || $0.email.lowercased() == acc.email.lowercased() }) {
                if acc.password.isEmpty && !existing.password.isEmpty { acc.password = existing.password }
                if acc.refreshToken.isEmpty && !existing.refreshToken.isEmpty { acc.refreshToken = existing.refreshToken }
                if acc.accessToken.isEmpty && !existing.accessToken.isEmpty { acc.accessToken = existing.accessToken }
            }
            if !acc.password.isEmpty || !acc.refreshToken.isEmpty || !acc.accessToken.isEmpty {
                hasAnyCredentials = true
            }
            addOrUpdateAccount(acc, testAndSync: false)
        }

        let importedCount = parsedAccounts.count
        if !parsedAccounts.isEmpty {
            if hasAnyCredentials {
                syncAllAccounts()
                showStatus("Imported \(importedCount) account\(importedCount == 1 ? "" : "s") securely")
            } else {
                errorBanner = "Imported \(importedCount) account(s) without passwords/tokens — tick \"Include passwords / OAuth tokens\" when exporting, or sign in under Settings."
                showStatus("Imported \(importedCount) account(s) (sign-in required)")
            }
        } else {
            showStatus("Imported 0 accounts")
        }
        return importedCount
    }

    public func handleIncomingUrl(_ url: URL) {
        guard url.scheme?.lowercased() == "burnmail" else { return }
        let host = url.host?.lowercased() ?? ""
        switch host {
        case "pair", "import":
            activeSheet = .configSyncImport(initialUri: url.absoluteString)
        case "compose":
            let comps = URLComponents(url: url, resolvingAgainstBaseURL: false)
            let to = comps?.queryItems?.first(where: { $0.name == "to" })?.value ?? ""
            let subj = comps?.queryItems?.first(where: { $0.name == "subject" })?.value ?? ""
            let body = comps?.queryItems?.first(where: { $0.name == "body" })?.value ?? ""
            let draft = LocalDraftItem(
                id: "", accountId: accounts.first?.id ?? "",
                to: to, cc: "", bcc: "", subject: subj, body: body,
                format: .markdown, inReplyTo: "", references: "",
                updatedMs: Int64(Date().timeIntervalSince1970 * 1000), attachments: []
            )
            activeSheet = .compose(draft: draft, replyTo: nil)
        default:
            break
        }
    }

    public func showStatus(_ text: String) {
        statusBanner = text
        Task {
            try? await Task.sleep(nanoseconds: 3_500_000_000)
            if self.statusBanner == text {
                self.statusBanner = nil
            }
        }
    }

    // MARK: - Rich Demo Seed Data (uses REAL burnmail_core Markdown -> litehtml pipeline!)

    private func populateDemoData(args: [String]) {
        let nowMs = Int64(Date().timeIntervalSince1970 * 1000)
        let demoAcc = MailAccount(
            id: "demo-lincube",
            email: "marser@lincube.top",
            displayName: "MARSER",
            provider: .imapSmtp,
            imapHost: "imap.lincube.top",
            smtpHost: "smtp.lincube.top"
        )
        let demoOutlook = MailAccount(
            id: "demo-outlook",
            email: "jimmy@outlook.com",
            displayName: "Jimmy",
            provider: .outlook,
            authKind: .oauth2
        )
        self.accounts = [demoAcc, demoOutlook]
        self.foldersByAccount[demoAcc.id] = [
            MailFolder(accountId: demoAcc.id, folderId: "INBOX", displayName: "Inbox", role: .inbox, totalCount: 18, unreadCount: 3),
            MailFolder(accountId: demoAcc.id, folderId: "Sent", displayName: "Sent", role: .sent, totalCount: 42, unreadCount: 0),
            MailFolder(accountId: demoAcc.id, folderId: "Archive", displayName: "Archive", role: .archive, totalCount: 120, unreadCount: 0),
            MailFolder(accountId: demoAcc.id, folderId: "Trash", displayName: "Trash", role: .trash, totalCount: 4, unreadCount: 0),
        ]
        self.foldersByAccount[demoOutlook.id] = [
            MailFolder(accountId: demoOutlook.id, folderId: "INBOX", displayName: "Inbox", role: .inbox, totalCount: 12, unreadCount: 1),
            MailFolder(accountId: demoOutlook.id, folderId: "Sent", displayName: "Sent Items", role: .sent, totalCount: 19, unreadCount: 0),
        ]

        let darkCompile = settings.themeMode == .dark
        let md1 = """
        # Welcome to BurnMail for Apple

        BurnMail renders HTML email directly onto **CoreGraphics & CoreText** via our shared C11 `burnmail_core` (`litehtml`) engine — **zero WKWebView**, instant startup, and native support for both **Liquid Glass** (iOS 26 / macOS Tahoe) and **Classic iOS 18 / macOS Sonoma**.

        > [!TIP]
        > Switch eras live in **Settings → Apple Design Era** to compare genuine `.glassEffect` optical refraction capsules against classic iOS 18 frosted materials and Sonoma vibrancy.

        | Era | Visual Language | Native Primitive |
        | --- | --- | --- |
        | **Liquid Glass** | iOS 26 / macOS Tahoe | `GlassEffectContainer` + `.glassEffect(.regular.interactive())` |
        | **Classic 18** | iOS 18 / macOS Sonoma | `.ultraThinMaterial` + Inset Grouped Chrome |

        ### Math & Code Support

        Inline Euler identity $e^{i\\pi} + 1 = 0$ and quadratic formula:

        $$x = \\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}$$

        ```swift
        GlassEffectContainer(spacing: 12) {
            CapsuleActionBar()
                .glassEffect(.regular.interactive(), in: .capsule)
        }
        ```
        """

        let md2 = """
        ## Cross-Device `burnmail://` Encrypted Pairing Ready

        Your desktop and mobile clients now share the exact same **OpenSSL 3 AES-256-GCM** pairing engine:

        - **LAN One-Time QR (`burnmail://pair?v=2&...`)**: zero credentials inside the QR payload, self-destructs after one fetch.
        - **Offline PIN Multi-Part QR (`burnmail://import?v=2&...`)**: PBKDF2-HMAC-SHA256 + SHA-256 chunk integrity for long OAuth refresh tokens.

        > [!NOTE]
        > Tap the **Settings → Sync & QR Transfer** card to generate a live pairing QR directly from CoreImage!
        """

        let md3 = """
        ### Weekly Design Review: Native Cross-Era Typography

        Hi team,

        We wrapped up the Windows 7 Aero Glass, Windows 8 Metro, Windows 11 Fluent 2, KDE Breeze, GNOME Adwaita, and Android 16 Material 3 Expressive screenshots. Next up is verifying **iPhone 18 Pro** and **macOS 27** native rendering!
        """

        func makeCompiledHtml(_ md: String) -> CompiledPreviewOutput {
            (try? core?.compileMarkdown(md, darkTheme: darkCompile))
                ?? CompiledPreviewOutput(html: "<p>\(md)</p>", plainText: md, inlineImages: [:])
        }

        let c1 = makeCompiledHtml(md1)
        let c2 = makeCompiledHtml(md2)
        let c3 = makeCompiledHtml(md3)

        let s1 = MailMessageSummary(
            accountId: demoAcc.id, folderId: "INBOX", uid: "1001", messageId: "<demo1@lincube.top>",
            subject: "Welcome to BurnMail — Liquid Glass & iOS 18 Native",
            snippet: "Zero-WebView CoreGraphics HTML rendering, native .glassEffect capsules, and instant era switching.",
            from: MailAddress(displayName: "MARSER", email: "marser@lincube.top"),
            to: [MailAddress(displayName: "Jimmy", email: "jimmy@lincube.top")],
            dateMs: nowMs - 1000 * 60 * 6, flags: 2, sizeBytes: 14820, hasAttachments: true
        )
        let s2 = MailMessageSummary(
            accountId: demoAcc.id, folderId: "INBOX", uid: "1002", messageId: "<demo2@lincube.top>",
            subject: "burnmail:// Encrypted LAN & Offline Multi-Part QR Sync",
            snippet: "AES-256-GCM one-time pairing and PBKDF2-protected offline multi-frame QR codes are live.",
            from: MailAddress(displayName: "Lincube Engineering", email: "eng@lincube.top"),
            to: [MailAddress(displayName: "Jimmy", email: "jimmy@lincube.top")],
            dateMs: nowMs - 1000 * 60 * 48, flags: 0, sizeBytes: 9410, hasAttachments: false
        )
        let s3 = MailMessageSummary(
            accountId: demoOutlook.id, folderId: "INBOX", uid: "1003", messageId: "<demo3@outlook.com>",
            subject: "Cross-Era Design Review — Apple Tahoe & Sonoma",
            snippet: "Wrapped up Aero, Metro, Fluent 2, Breeze, Adwaita, and MD3 Expressive; testing Apple native next!",
            from: MailAddress(displayName: "Apple HIG Lab", email: "design@lincube.top"),
            to: [MailAddress(displayName: "Jimmy", email: "jimmy@outlook.com")],
            dateMs: nowMs - 1000 * 60 * 60 * 4, flags: 1, sizeBytes: 6120, hasAttachments: false
        )
        let s4 = MailMessageSummary(
            accountId: demoOutlook.id, folderId: "INBOX", uid: "1004", messageId: "<demo4@outlook.com>",
            subject: "Microsoft Account Security — OAuth 2.0 PKCE Connected",
            snippet: "Your consumer Outlook mailbox signed in via PKCE S256 with automatic background refresh.",
            from: MailAddress(displayName: "Microsoft Security", email: "security@accountprotection.microsoft.com"),
            to: [MailAddress(displayName: "Jimmy", email: "jimmy@outlook.com")],
            dateMs: nowMs - 1000 * 60 * 60 * 26, flags: 1, sizeBytes: 4280, hasAttachments: false
        )
        let s5 = MailMessageSummary(
            accountId: demoAcc.id, folderId: "INBOX", uid: "1005", messageId: "<demo5@lincube.top>",
            subject: "Offline SQLite Drafts & IMAP IDLE Push Active",
            snippet: "Write Markdown or Typst drafts on a flight — BurnMail persists attachments locally until send.",
            from: MailAddress(displayName: "BurnMail Core", email: "core@lincube.top"),
            to: [MailAddress(displayName: "Jimmy", email: "jimmy@lincube.top")],
            dateMs: nowMs - 1000 * 60 * 60 * 50, flags: 3, sizeBytes: 7850, hasAttachments: true
        )

        self.messages = [s1, s2, s3, s4, s5]
        self.demoDetails[s1.id] = MailMessageDetail(
            summary: s1, cc: [], bodyPlain: c1.plainText, bodyHtml: c1.html,
            attachments: [
                MailAttachmentMeta(partId: "2", filename: "BurnMail-Apple-Spec.pdf", mimeType: "application/pdf", contentId: "", sizeBytes: 284_160, isInline: false),
                MailAttachmentMeta(partId: "3", filename: "LiquidGlass-Tokens.json", mimeType: "application/json", contentId: "", sizeBytes: 12_480, isInline: false)
            ],
            inlineImages: c1.inlineImages
        )
        self.demoDetails[s2.id] = MailMessageDetail(summary: s2, cc: [], bodyPlain: c2.plainText, bodyHtml: c2.html, attachments: [], inlineImages: c2.inlineImages)
        self.demoDetails[s3.id] = MailMessageDetail(summary: s3, cc: [], bodyPlain: c3.plainText, bodyHtml: c3.html, attachments: [], inlineImages: c3.inlineImages)
        self.demoDetails[s4.id] = MailMessageDetail(summary: s4, cc: [], bodyPlain: s4.snippet, bodyHtml: "<p>\(s4.snippet)</p>", attachments: [], inlineImages: [:])
        self.demoDetails[s5.id] = MailMessageDetail(summary: s5, cc: [], bodyPlain: s5.snippet, bodyHtml: "<p>\(s5.snippet)</p>", attachments: [], inlineImages: [:])

        self.localDrafts = [
            LocalDraftItem(
                id: "draft-demo-1", accountId: demoAcc.id,
                to: "team@lincube.top", cc: "", bcc: "",
                subject: "Release Notes — BurnMail Apple Edition",
                body: "# Release Notes\n\nNative **Liquid Glass** & **iOS 18 / macOS Sonoma** support is ready!\n\n$$\\sum_{k=1}^{\\infty} \\frac{1}{k^2} = \\frac{\\pi^2}{6}$$",
                format: .markdown, inReplyTo: "", references: "",
                updatedMs: nowMs - 1000 * 60 * 15, attachments: []
            )
        ]

        // Optional automated launch screen jump
        if args.contains("--screen=reader") {
            selectedMessage = s1
            selectedDetail = demoDetails[s1.id]
        } else if args.contains("--screen=settings") {
            activeSheet = .settings
        } else if args.contains("--screen=qr") {
            activeSheet = .configSyncExport
        } else if args.contains("--screen=compose") {
            activeSheet = .compose(draft: localDrafts.first, replyTo: nil)
        } else {
            #if os(macOS)
            selectedMessage = s1
            selectedDetail = demoDetails[s1.id]
            #endif
        }
    }
}
