import Foundation
import SwiftUI

// MARK: - Apple Design Era & Appearance

public enum AppleDesignEra: String, CaseIterable, Identifiable, Codable {
    case liquidGlass = "liquidglass"
    case classic18Sonoma = "sonoma"

    public var id: String { rawValue }

    public var title: String {
        switch self {
        case .liquidGlass:
            return "Liquid Glass"
        case .classic18Sonoma:
            #if os(macOS)
            return "macOS Sonoma"
            #else
            return "iOS 18"
            #endif
        }
    }

    public var subtitle: String {
        switch self {
        case .liquidGlass:
            return "iOS 26 / macOS Tahoe"
        case .classic18Sonoma:
            return "iOS 18 / macOS Sonoma"
        }
    }

    public var descriptionText: String {
        switch self {
        case .liquidGlass:
            return "Native translucent Liquid Glass capsules, optical refraction containers, floating search & action bars, and specular edge highlights."
        case .classic18Sonoma:
            return "Classic Apple frosted vibrancy, docked translucent bars, segmented filter controls, and inset grouped typography."
        }
    }

    public var iconAssetName: String {
        switch self {
        case .liquidGlass: return "BurnMailIconLiquidGlass"
        case .classic18Sonoma: return "BurnMailIconSonoma"
        }
    }

    public var alternateAppIconName: String? {
        switch self {
        case .liquidGlass: return nil // Primary AppIconLiquidGlass
        case .classic18Sonoma: return "AppIcon" // Alternate Sonoma/iOS 18 icon
        }
    }
}

public enum AppleThemeMode: String, CaseIterable, Identifiable, Codable {
    case system
    case light
    case dark

    public var id: String { rawValue }

    public var title: String {
        switch self {
        case .system: return "System"
        case .light: return "Light"
        case .dark: return "Dark"
        }
    }

    public var preferredColorScheme: ColorScheme? {
        switch self {
        case .system: return nil
        case .light: return .light
        case .dark: return .dark
        }
    }
}

public enum AppleAccentChoice: String, CaseIterable, Identifiable, Codable {
    case flame
    case appleBlue
    case indigo
    case teal
    case rose

    public var id: String { rawValue }

    public var title: String {
        switch self {
        case .flame: return "BurnMail Flame"
        case .appleBlue: return "Apple Blue"
        case .indigo: return "Indigo"
        case .teal: return "Ocean Teal"
        case .rose: return "Coral Rose"
        }
    }

    public var color: Color {
        switch self {
        case .flame: return Color(red: 0.96, green: 0.36, blue: 0.17)
        case .appleBlue: return Color(red: 0.0, green: 0.48, blue: 1.0)
        case .indigo: return Color(red: 0.35, green: 0.34, blue: 0.84)
        case .teal: return Color(red: 0.19, green: 0.69, blue: 0.78)
        case .rose: return Color(red: 1.0, green: 0.22, blue: 0.37)
        }
    }
}

// MARK: - Mail Accounts & Settings

public enum MailProviderKind: String, Codable, CaseIterable, Identifiable {
    case imapSmtp = "imap_smtp"
    case gmail = "gmail"
    case outlook = "outlook"

    public var id: String { rawValue }

    public var displayName: String {
        switch self {
        case .imapSmtp: return "IMAP / SMTP"
        case .gmail: return "Gmail"
        case .outlook: return "Outlook / Microsoft 365"
        }
    }
}

public enum MailAuthKind: String, Codable {
    case password
    case oauth2
}

public enum MailSecurityMode: String, Codable, CaseIterable, Identifiable {
    case implicitTls = "tls"
    case startTls = "starttls"
    case none = "none"

    public var id: String { rawValue }
}

public struct MailAccount: Identifiable, Codable, Hashable {
    public var id: String
    public var email: String
    public var displayName: String
    public var provider: MailProviderKind
    public var authKind: MailAuthKind
    public var imapHost: String
    public var imapPort: Int
    public var imapSecurity: MailSecurityMode
    public var smtpHost: String
    public var smtpPort: Int
    public var smtpSecurity: MailSecurityMode
    public var username: String
    public var oauthTenant: String
    public var oauthClientId: String
    public var tokenExpiresAtMs: Int64

    // Non-persisted in UserDefaults (stored in Keychain)
    public var password: String = ""
    public var accessToken: String = ""
    public var refreshToken: String = ""

    enum CodingKeys: String, CodingKey {
        case id, email, displayName, provider, authKind
        case imapHost, imapPort, imapSecurity
        case smtpHost, smtpPort, smtpSecurity
        case username, oauthTenant, oauthClientId, tokenExpiresAtMs
    }

    public init(
        id: String = UUID().uuidString,
        email: String,
        displayName: String = "",
        provider: MailProviderKind = .imapSmtp,
        authKind: MailAuthKind = .password,
        imapHost: String = "",
        imapPort: Int = 993,
        imapSecurity: MailSecurityMode = .implicitTls,
        smtpHost: String = "",
        smtpPort: Int = 465,
        smtpSecurity: MailSecurityMode = .implicitTls,
        username: String = "",
        oauthTenant: String = "consumers",
        oauthClientId: String = "",
        tokenExpiresAtMs: Int64 = 0,
        password: String = "",
        accessToken: String = "",
        refreshToken: String = ""
    ) {
        self.id = id
        self.email = email
        self.displayName = displayName
        self.provider = provider
        self.authKind = authKind
        self.imapHost = imapHost
        self.imapPort = imapPort
        self.imapSecurity = imapSecurity
        self.smtpHost = smtpHost
        self.smtpPort = smtpPort
        self.smtpSecurity = smtpSecurity
        self.username = username.isEmpty ? email : username
        self.oauthTenant = oauthTenant
        self.oauthClientId = oauthClientId
        self.tokenExpiresAtMs = tokenExpiresAtMs
        self.password = password
        self.accessToken = accessToken
        self.refreshToken = refreshToken
    }
}

public struct AppSettings: Codable, Equatable {
    public var era: AppleDesignEra = .liquidGlass
    public var themeMode: AppleThemeMode = .system
    public var accent: AppleAccentChoice = .flame
    public var autoRefreshMinutes: Int = 15
    public var notificationsEnabled: Bool = true
    public var imapIdleEnabled: Bool = true
    public var loadRemoteImages: Bool = true
}

// MARK: - Folders, Messages & Drafts

public enum MailFolderRole: Int, Codable, Hashable {
    case custom = 0
    case inbox = 1
    case sent = 2
    case drafts = 3
    case trash = 4
    case junk = 5
    case archive = 6
    case all = 7

    public var systemImage: String {
        switch self {
        case .inbox: return "tray"
        case .sent: return "paperplane"
        case .drafts: return "doc.text"
        case .trash: return "trash"
        case .junk: return "xmark.bin"
        case .archive: return "archivebox"
        case .all: return "mail.stack"
        case .custom: return "folder"
        }
    }
}

public struct MailFolder: Identifiable, Hashable {
    public var id: String { "\(accountId)::\(folderId)" }
    public let accountId: String
    public let folderId: String
    public let displayName: String
    public let role: MailFolderRole
    public let totalCount: Int
    public let unreadCount: Int
}

public struct MailAddress: Hashable, Codable {
    public let displayName: String
    public let email: String

    public var formatted: String {
        displayName.isEmpty ? email : "\(displayName) <\(email)>"
    }

    public var shortName: String {
        displayName.isEmpty ? email : displayName
    }
}

public struct MailMessageSummary: Identifiable, Hashable {
    public var id: String { "\(accountId)::\(folderId)::\(uid)" }
    public let accountId: String
    public let folderId: String
    public let uid: String
    public let messageId: String
    public let subject: String
    public let snippet: String
    public let from: MailAddress
    public let to: [MailAddress]
    public let dateMs: Int64
    public var flags: UInt32
    public let sizeBytes: UInt64
    public let hasAttachments: Bool

    public var isRead: Bool { (flags & 1) != 0 }
    public var isFlagged: Bool { (flags & 2) != 0 }
    public var isAnswered: Bool { (flags & 4) != 0 }

    public var date: Date {
        Date(timeIntervalSince1970: TimeInterval(dateMs) / 1000.0)
    }

    public var formattedShortDate: String {
        let cal = Calendar.current
        let fmt = DateFormatter()
        if cal.isDateInToday(date) {
            fmt.dateFormat = "HH:mm"
        } else if cal.isDateInYesterday(date) {
            return "Yesterday"
        } else {
            fmt.dateFormat = "MMM d"
        }
        return fmt.string(from: date)
    }
}

public struct MailAttachmentMeta: Identifiable, Hashable {
    public var id: String { "\(partId)::\(filename)" }
    public let partId: String
    public let filename: String
    public let mimeType: String
    public let contentId: String
    public let sizeBytes: UInt64
    public let isInline: Bool

    public var formattedSize: String {
        ByteCountFormatter.string(fromByteCount: Int64(sizeBytes), countStyle: .file)
    }
}

public struct MailMessageDetail: Hashable {
    public let summary: MailMessageSummary
    public let cc: [MailAddress]
    public let bodyPlain: String
    public let bodyHtml: String
    public let attachments: [MailAttachmentMeta]
    public let inlineImages: [String: Data] // cid -> raw image bytes
}

public enum MessageFilter: String, CaseIterable, Identifiable {
    case all = "All"
    case unread = "Unread"
    case flagged = "Flagged"

    public var id: String { rawValue }
}

public enum SidebarDestination: Hashable {
    case allInboxes
    case localDrafts
    case folder(accountId: String, folderId: String, title: String)
}

public enum ComposeFormat: String, CaseIterable, Identifiable, Codable {
    case markdown = "markdown"
    case typst = "typst"
    case plain = "plain"

    public var id: String { rawValue }

    public var label: String {
        switch self {
        case .markdown: return "Markdown"
        case .typst: return "Typst"
        case .plain: return "Plain"
        }
    }
}

public struct ComposeAttachment: Identifiable, Hashable {
    public let id: UUID
    public let filename: String
    public let mimeType: String
    public let data: Data

    public init(id: UUID = UUID(), filename: String, mimeType: String, data: Data) {
        self.id = id
        self.filename = filename
        self.mimeType = mimeType
        self.data = data
    }

    public var formattedSize: String {
        ByteCountFormatter.string(fromByteCount: Int64(data.count), countStyle: .file)
    }
}

public struct LocalDraftItem: Identifiable, Hashable {
    public let id: String
    public var accountId: String
    public var to: String
    public var cc: String
    public var bcc: String
    public var subject: String
    public var body: String
    public var format: ComposeFormat
    public var inReplyTo: String
    public var references: String
    public var updatedMs: Int64
    public var attachments: [ComposeAttachment]

    public var updatedDate: Date {
        Date(timeIntervalSince1970: TimeInterval(updatedMs) / 1000.0)
    }
}

public struct CompiledPreviewOutput {
    public let html: String
    public let plainText: String
    public let inlineImages: [String: Data]
}
