import AuthenticationServices
import Combine
import CoreImage
import CoreImage.CIFilterBuiltins
import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif

// MARK: - Native System Form Settings (100% UIKit / AppKit System Chrome)

public struct SettingsAndSyncView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss

    private var accent: Color { app.settings.accent.color }

    private var isCompatibilityEra: Bool {
        (Bundle.main.object(forInfoDictionaryKey: "UIDesignRequiresCompatibility") as? Bool) == true
    }

    private var activeEra: AppleDesignEra {
        isCompatibilityEra ? .classic18Sonoma : .liquidGlass
    }

    public init() {}

    public var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack(spacing: 12) {
                        ForEach(AppleDesignEra.allCases) { option in
                            let selected = app.settings.era == option
                            Button {
                                withAnimation(.spring(response: 0.32, dampingFraction: 0.84)) {
                                    app.updateSettings { $0.era = option }
                                }
                            } label: {
                                VStack(alignment: .leading, spacing: 8) {
                                    HStack {
                                        EraAppIconBadge(era: option, size: 42)
                                        Spacer()
                                        Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                                            .font(.title3)
                                            .foregroundStyle(selected ? accent : .secondary.opacity(0.45))
                                    }
                                    Text(option.title)
                                        .font(.subheadline.weight(.semibold))
                                        .foregroundStyle(.primary)
                                    Text(option.subtitle)
                                        .font(.caption2)
                                        .foregroundStyle(selected ? accent : .secondary)
                                }
                                .padding(12)
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .background(
                                    RoundedRectangle(cornerRadius: 14, style: .continuous)
                                        .fill(selected ? accent.opacity(0.12) : Color.primary.opacity(0.04))
                                )
                                .overlay(
                                    RoundedRectangle(cornerRadius: 14, style: .continuous)
                                        .strokeBorder(selected ? accent : Color.primary.opacity(0.08), lineWidth: selected ? 1.8 : 0.6)
                                )
                            }
                            .buttonStyle(.plain)
                        }
                    }
                    .padding(.vertical, 4)
                } header: {
                    Text("Apple Design Era")
                } footer: {
                    Text(app.settings.era == .liquidGlass
                         ? "Liquid Glass uses native iOS 26/27 & macOS Tahoe floating TabView, search orb, and glass toolbar capsules."
                         : "Classic 18 / Sonoma restores the classic iOS 18 Apple Mail docked bottom bar, segmented filter, frosted navigation bar, and Sonoma icon.")
                }

                Section("Appearance") {
                    Picker("Theme", selection: Binding(
                        get: { app.settings.themeMode },
                        set: { val in app.updateSettings { $0.themeMode = val } }
                    )) {
                        ForEach(AppleThemeMode.allCases) { mode in
                            Text(mode.title).tag(mode)
                        }
                    }
                    .pickerStyle(.segmented)

                    HStack {
                        Text("Accent Tint")
                        Spacer()
                        HStack(spacing: 10) {
                            ForEach(AppleAccentChoice.allCases) { choice in
                                let active = app.settings.accent == choice
                                Button {
                                    app.updateSettings { $0.accent = choice }
                                } label: {
                                    Circle()
                                        .fill(choice.color.gradient)
                                        .frame(width: 24, height: 24)
                                        .overlay(
                                            Circle()
                                                .strokeBorder(Color.white, lineWidth: active ? 2 : 0)
                                        )
                                        .overlay(
                                            Circle()
                                                .strokeBorder(choice.color, lineWidth: active ? 2 : 0)
                                                .padding(-2.5)
                                        )
                                }
                                .buttonStyle(.plain)
                                .help(choice.title)
                            }
                        }
                    }
                }

                Section {
                    if app.accounts.isEmpty {
                        Text("No email accounts connected yet.")
                            .foregroundStyle(.secondary)
                    } else {
                        ForEach(app.accounts) { acc in
                            HStack(spacing: 12) {
                                Image(systemName: acc.authKind == .oauth2 ? "checkmark.shield.fill" : "envelope.fill")
                                    .foregroundStyle(accent)
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(acc.email)
                                        .font(.subheadline.weight(.semibold))
                                    Text("\(acc.provider.displayName) • \(acc.authKind == .oauth2 ? "OAuth 2.0 PKCE" : "IMAP/SMTP")")
                                        .font(.caption)
                                        .foregroundStyle(.secondary)
                                }
                                Spacer()
                                Button(role: .destructive) {
                                    app.removeAccount(acc)
                                } label: {
                                    Image(systemName: "trash")
                                }
                                .buttonStyle(.borderless)
                            }
                        }
                    }

                    Button {
                        app.activeSheet = .addAccount
                    } label: {
                        Label("Add Account…", systemImage: "plus.circle.fill")
                    }
                } header: {
                    Text("Connected Accounts")
                }

                Section {
                    Button {
                        app.activeSheet = .configSyncExport
                    } label: {
                        Label("Export / Pair via QR (LAN AES-256-GCM)", systemImage: "qrcode")
                    }
                    Button {
                        app.activeSheet = .configSyncImport(initialUri: nil)
                    } label: {
                        Label("Import burnmail:// URI or Multi-Part QR", systemImage: "square.and.arrow.down")
                    }
                } header: {
                    Text("burnmail:// Device Sync")
                } footer: {
                    Text("Sync accounts, OAuth tokens, and preferences across Windows, Linux, Android, macOS, and iOS with one-time LAN AES-256-GCM pairing or PBKDF2 PIN-protected multi-part QR codes.")
                }

                Section("Sync & Notifications") {
                    Picker("Auto-Refresh Inbox", selection: Binding(
                        get: { app.settings.autoRefreshMinutes },
                        set: { val in app.updateSettings { $0.autoRefreshMinutes = val } }
                    )) {
                        Text("Off").tag(0)
                        Text("5 min").tag(5)
                        Text("15 min").tag(15)
                        Text("30 min").tag(30)
                        Text("60 min").tag(60)
                    }

                    Toggle("Real-Time IMAP IDLE Push", isOn: Binding(
                        get: { app.settings.imapIdleEnabled },
                        set: { val in app.updateSettings { $0.imapIdleEnabled = val } }
                    ))

                    Toggle("New Mail Notifications", isOn: Binding(
                        get: { app.settings.notificationsEnabled },
                        set: { val in app.updateSettings { $0.notificationsEnabled = val } }
                    ))

                    Toggle("Load Remote HTML Images", isOn: Binding(
                        get: { app.settings.loadRemoteImages },
                        set: { val in app.updateSettings { $0.loadRemoteImages = val } }
                    ))
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Settings")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
                .eraToolbarChrome(app.settings.era)
            }
        }
        #if os(macOS)
        .frame(minWidth: 520, minHeight: 580)
        #endif
    }
}

// MARK: - Add Account Sheet (Outlook OAuth 2.0 + Manual IMAP/SMTP)

public struct AddAccountSheetView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss

    @State private var email = ""
    @State private var displayName = ""
    @State private var password = ""
    @State private var imapHost = ""
    @State private var imapPort = "993"
    @State private var smtpHost = ""
    @State private var smtpPort = "465"
    @State private var isWorking = false
    @State private var errorMsg: String?
    @State private var oauthAnchor = WebAuthPresentationAnchor()

    public var body: some View {
        NavigationStack {
            Form {
                Section("Quick Sign In") {
                    Button {
                        startOutlookOAuth()
                    } label: {
                        HStack {
                            Label("Sign in with Outlook (OAuth 2.0 PKCE)", systemImage: "person.badge.key.fill")
                            Spacer()
                            if isWorking { ProgressView().controlSize(.small) }
                        }
                    }
                    .disabled(isWorking)
                }

                Section("Manual IMAP / SMTP") {
                    TextField("Email address", text: $email)
                    TextField("Display name (optional)", text: $displayName)
                    SecureField("Password / App Password", text: $password)
                    HStack {
                        TextField("IMAP Host", text: $imapHost)
                        TextField("Port", text: $imapPort)
                            .frame(width: 64)
                    }
                    HStack {
                        TextField("SMTP Host", text: $smtpHost)
                        TextField("Port", text: $smtpPort)
                            .frame(width: 64)
                    }
                    if let err = errorMsg {
                        Text(err).font(.caption).foregroundStyle(.red)
                    }
                    Button("Save & Sync Account") {
                        saveManualAccount()
                    }
                    .disabled(email.isEmpty || imapHost.isEmpty || smtpHost.isEmpty)
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Add Account")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                .eraToolbarChrome(app.settings.era)
            }
        }
        #if os(macOS)
        .frame(minWidth: 460, minHeight: 480)
        #endif
    }

    private func saveManualAccount() {
        let acc = MailAccount(
            email: email.trimmingCharacters(in: .whitespacesAndNewlines),
            displayName: displayName.trimmingCharacters(in: .whitespacesAndNewlines),
            provider: .imapSmtp,
            authKind: .password,
            imapHost: imapHost.trimmingCharacters(in: .whitespacesAndNewlines),
            imapPort: Int(imapPort) ?? 993,
            smtpHost: smtpHost.trimmingCharacters(in: .whitespacesAndNewlines),
            smtpPort: Int(smtpPort) ?? 465,
            password: password
        )
        app.addOrUpdateAccount(acc)
        dismiss()
    }

    private func startOutlookOAuth() {
        guard let core = app.core else { return }
        errorMsg = nil
        isWorking = true
        let resolved = core.resolveOutlookClientId()
        let redirect = "burnmail://oauth/callback"
        do {
            let req = try core.buildOutlookAuthRequest(clientId: resolved.clientId, tenant: resolved.tenant, redirectUri: redirect)
            guard let authUrl = URL(string: req.url) else {
                isWorking = false
                return
            }
            let session = ASWebAuthenticationSession(url: authUrl, callbackURLScheme: "burnmail") { callbackUrl, err in
                if let err {
                    Task { @MainActor in
                        isWorking = false
                        errorMsg = err.localizedDescription
                    }
                    return
                }
                guard let callbackUrl,
                      let comps = URLComponents(url: callbackUrl, resolvingAgainstBaseURL: false),
                      let code = comps.queryItems?.first(where: { $0.name == "code" })?.value else {
                    Task { @MainActor in
                        isWorking = false
                        errorMsg = "Authorization code missing from redirect"
                    }
                    return
                }
                Task.detached {
                    do {
                        let tokens = try core.exchangeOutlookCode(
                            clientId: resolved.clientId,
                            tenant: resolved.tenant,
                            redirectUri: redirect,
                            code: code,
                            verifier: req.verifier
                        )
                        await MainActor.run {
                            let acc = MailAccount(
                                email: tokens.email.isEmpty ? "outlook-user@outlook.com" : tokens.email,
                                displayName: tokens.name,
                                provider: .outlook,
                                authKind: .oauth2,
                                oauthTenant: resolved.tenant,
                                oauthClientId: resolved.clientId,
                                tokenExpiresAtMs: tokens.expiresAtMs,
                                accessToken: tokens.accessToken,
                                refreshToken: tokens.refreshToken
                            )
                            isWorking = false
                            app.addOrUpdateAccount(acc)
                            dismiss()
                        }
                    } catch {
                        await MainActor.run {
                            isWorking = false
                            errorMsg = error.localizedDescription
                        }
                    }
                }
            }
            session.presentationContextProvider = oauthAnchor
            session.prefersEphemeralWebBrowserSession = false
            session.start()
        } catch {
            isWorking = false
            errorMsg = error.localizedDescription
        }
    }
}

private final class WebAuthPresentationAnchor: NSObject, ASWebAuthenticationPresentationContextProviding {
    func presentationAnchor(for session: ASWebAuthenticationSession) -> ASPresentationAnchor {
        #if os(macOS)
        return NSApp.keyWindow ?? NSApp.windows.first ?? ASPresentationAnchor()
        #else
        let scene = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
        return scene?.windows.first(where: \.isKeyWindow) ?? scene?.windows.first ?? ASPresentationAnchor()
        #endif
    }
}

// MARK: - Native CoreImage QR Generator + Config Transfer Export / Import

struct NativeQrCodeView: View {
    let payload: String
    private let context = CIContext()

    var body: some View {
        Group {
            if let cgImage = renderQrImage(from: payload) {
                #if os(macOS)
                Image(nsImage: NSImage(cgImage: cgImage, size: NSSize(width: 240, height: 240)))
                    .interpolation(.none)
                    .resizable()
                    .scaledToFit()
                #else
                Image(uiImage: UIImage(cgImage: cgImage))
                    .interpolation(.none)
                    .resizable()
                    .scaledToFit()
                #endif
            } else {
                ProgressView()
            }
        }
        .padding(14)
        .background(Color.white, in: RoundedRectangle(cornerRadius: 16, style: .continuous))
        .shadow(color: .black.opacity(0.08), radius: 6, y: 2)
    }

    private func renderQrImage(from text: String) -> CGImage? {
        let filter = CIFilter.qrCodeGenerator()
        filter.message = Data(text.utf8)
        filter.correctionLevel = "M"
        guard let output = filter.outputImage else { return nil }
        let scaled = output.transformed(by: CGAffineTransform(scaleX: 10, y: 10))
        return context.createCGImage(scaled, from: scaled.extent)
    }
}

public struct ConfigSyncExportView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss

    enum ExportMode: String, CaseIterable, Identifiable {
        case lanOneTime = "LAN One-Time"
        case offlinePin = "Offline PIN Multi-QR"
        var id: String { rawValue }
    }

    @State private var mode: ExportMode = .lanOneTime
    @State private var lanUri: String = ""
    @State private var lanRemaining: UInt32 = 120
    @State private var lanDelivered: Bool = false
    @State private var offlinePin: String = ""
    @State private var offlineFrames: [String] = []
    @State private var currentFrameIndex: Int = 0
    @State private var errorMsg: String?

    private let pollTimer = Timer.publish(every: 1.0, on: .main, in: .common).autoconnect()
    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        NavigationStack {
            Form {
                Section {
                    Picker("Transfer Mode", selection: $mode) {
                        ForEach(ExportMode.allCases) { m in
                            Text(m.rawValue).tag(m)
                        }
                    }
                    .labelsHidden()
                    .pickerStyle(.segmented)
                }

                if mode == .lanOneTime {
                    Section {
                        VStack(spacing: 14) {
                            HStack(spacing: 8) {
                                Image(systemName: lanDelivered ? "checkmark.seal.fill" : "lock.shield.fill")
                                    .foregroundStyle(lanDelivered ? .green : accent)
                                Text(lanDelivered ? "Delivered & Wiped!" : "AES-256-GCM One-Time Pairing (\(lanRemaining)s)")
                                    .font(.subheadline.weight(.semibold))
                            }

                            if !lanUri.isEmpty {
                                NativeQrCodeView(payload: lanUri)
                                    .frame(width: 220, height: 220)
                            }

                            HStack(spacing: 12) {
                                Button {
                                    copyToClipboard(lanUri)
                                    app.showStatus("Copied burnmail://pair URI")
                                } label: {
                                    Label("Copy URI", systemImage: "doc.on.doc")
                                }
                                .buttonStyle(.bordered)

                                Button {
                                    startLanSession()
                                } label: {
                                    Label("Regenerate", systemImage: "arrow.clockwise")
                                }
                                .buttonStyle(.borderedProminent)
                            }
                        }
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 8)
                    } footer: {
                        Text("Zero credentials are stored in this QR code. Your receiving device fetches the AES-256-GCM ciphertext once over LAN, then memory is wiped automatically.")
                    }
                } else {
                    Section("Offline PIN Multi-Part QR") {
                        HStack {
                            SecureField("Optional PIN (PBKDF2 + AES-256-GCM)", text: $offlinePin)
                            Button("Encode") {
                                regenerateOfflineFrames()
                            }
                            .buttonStyle(.borderedProminent)
                        }

                        if !offlineFrames.isEmpty {
                            let idx = min(currentFrameIndex, offlineFrames.count - 1)
                            VStack(spacing: 12) {
                                NativeQrCodeView(payload: offlineFrames[idx])
                                    .frame(width: 220, height: 220)

                                HStack {
                                    Button {
                                        currentFrameIndex = max(0, currentFrameIndex - 1)
                                    } label: {
                                        Image(systemName: "chevron.left")
                                    }
                                    .disabled(currentFrameIndex == 0)
                                    .buttonStyle(.bordered)

                                    Spacer()
                                    Text("Frame \(idx + 1) of \(offlineFrames.count)")
                                        .font(.subheadline.weight(.semibold).monospacedDigit())
                                    Spacer()

                                    Button {
                                        currentFrameIndex = min(offlineFrames.count - 1, currentFrameIndex + 1)
                                    } label: {
                                        Image(systemName: "chevron.right")
                                    }
                                    .disabled(currentFrameIndex >= offlineFrames.count - 1)
                                    .buttonStyle(.bordered)
                                }

                                ProgressView(value: Double(idx + 1), total: Double(max(1, offlineFrames.count)))
                                    .tint(accent)

                                Button {
                                    copyToClipboard(offlineFrames[idx])
                                    app.showStatus("Copied QR frame \(idx + 1)/\(offlineFrames.count)")
                                } label: {
                                    Label("Copy Frame URI", systemImage: "doc.on.doc")
                                }
                                .buttonStyle(.bordered)
                            }
                            .frame(maxWidth: .infinity)
                            .padding(.vertical, 8)
                        }
                    }
                }

                if let err = errorMsg {
                    Section {
                        Text(err).font(.caption).foregroundStyle(.red)
                    }
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Sync & Pair QR")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") {
                        app.core?.stopLanTransfer()
                        dismiss()
                    }
                }
                .eraToolbarChrome(app.settings.era)
            }
            .onAppear { startLanSession() }
            .onDisappear { app.core?.stopLanTransfer() }
            .onChange(of: mode) { _, newMode in
                if newMode == .lanOneTime {
                    startLanSession()
                } else {
                    app.core?.stopLanTransfer()
                    regenerateOfflineFrames()
                }
            }
            .onReceive(pollTimer) { _ in
                guard mode == .lanOneTime, let core = app.core else { return }
                let (st, rem) = core.pollLanTransferStatus()
                lanRemaining = rem
                if st == 1 { lanDelivered = true }
            }
        }
        #if os(macOS)
        .frame(minWidth: 460, minHeight: 540)
        #endif
    }

    private func startLanSession() {
        errorMsg = nil
        lanDelivered = false
        guard let core = app.core else { return }
        do {
            let json = app.buildExportPayloadJson()
            lanUri = try core.startLanTransfer(payloadJson: json, ttlSeconds: 120)
            lanRemaining = 120
        } catch {
            errorMsg = error.localizedDescription
        }
    }

    private func regenerateOfflineFrames() {
        errorMsg = nil
        guard let core = app.core else { return }
        do {
            let json = app.buildExportPayloadJson()
            offlineFrames = try core.encodeOfflineTransfer(payloadJson: json, pin: offlinePin, maxChunkChars: 400)
            currentFrameIndex = 0
        } catch {
            errorMsg = error.localizedDescription
        }
    }

    private func copyToClipboard(_ text: String) {
        #if os(macOS)
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
        #else
        UIPasteboard.general.string = text
        #endif
    }
}

public struct ConfigSyncImportView: View {
    public let initialUri: String?
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss

    @State private var uriInput: String = ""
    @State private var pinInput: String = ""
    @State private var collectedFrames: [String] = []
    @State private var statusMessage: String?
    @State private var errorMessage: String?
    @State private var isWorking: Bool = false

    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        NavigationStack {
            Form {
                Section("burnmail:// URI or Multi-Part Frames") {
                    TextEditor(text: $uriInput)
                        .font(.system(.footnote, design: .monospaced))
                        .frame(minHeight: 110)

                    SecureField("PIN (only if encrypted offline QR)", text: $pinInput)

                    if !collectedFrames.isEmpty {
                        Text("Collected \(collectedFrames.count) offline QR frame(s).")
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(accent)
                    }
                    if let msg = statusMessage {
                        Text(msg).font(.caption).foregroundStyle(.green)
                    }
                    if let err = errorMessage {
                        Text(err).font(.caption).foregroundStyle(.red)
                    }
                }

                Section {
                    Button("Add Frame") {
                        addFrameOrImport(forceImport: false)
                    }
                    .disabled(uriInput.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)

                    Button {
                        addFrameOrImport(forceImport: true)
                    } label: {
                        if isWorking { ProgressView().controlSize(.small) } else { Text("Import Now") }
                    }
                    .disabled(isWorking)
                }
            }
            .formStyle(.grouped)
            .navigationTitle("Import Configuration")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Close") { dismiss() }
                }
                .eraToolbarChrome(app.settings.era)
            }
            .onAppear {
                if let u = initialUri, !u.isEmpty {
                    uriInput = u
                }
            }
        }
        #if os(macOS)
        .frame(minWidth: 460, minHeight: 400)
        #endif
    }

    private func addFrameOrImport(forceImport: Bool) {
        errorMessage = nil
        statusMessage = nil
        let trimmed = uriInput.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let core = app.core else { return }

        if trimmed.lowercased().hasPrefix("burnmail://pair") {
            isWorking = true
            Task.detached {
                do {
                    let json = try core.fetchLanTransfer(pairUri: trimmed)
                    await MainActor.run {
                        isWorking = false
                        do {
                            let count = try app.applyImportedPayloadJson(json)
                            statusMessage = "Imported \(count) account(s) via LAN AES-256-GCM!"
                            dismiss()
                        } catch {
                            errorMessage = error.localizedDescription
                        }
                    }
                } catch {
                    await MainActor.run {
                        isWorking = false
                        errorMessage = error.localizedDescription
                    }
                }
            }
            return
        }

        if !trimmed.isEmpty {
            let lines = trimmed.split(separator: "\n").map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
            for l in lines where !collectedFrames.contains(l) {
                collectedFrames.append(l)
            }
            uriInput = ""
        }

        if !forceImport {
            statusMessage = "Queued \(collectedFrames.count) frame(s). Scan/paste next frame or tap Import Now."
            return
        }

        do {
            // Support direct unencrypted v1 single URI (`burnmail://import?v=1&d=<base64url>`),
            // raw JSON payload, and v2 encrypted/unencrypted multi-part frames seamlessly.
            let json: String
            if collectedFrames.count == 1, let single = collectedFrames.first {
                if single.hasPrefix("{") {
                    json = single
                } else if let v1Json = Self.decodeLegacyV1ImportUri(single) {
                    json = v1Json
                } else {
                    json = try core.decodeOfflineTransfer(frames: collectedFrames, pin: pinInput)
                }
            } else {
                json = try core.decodeOfflineTransfer(frames: collectedFrames, pin: pinInput)
            }
            let count = try app.applyImportedPayloadJson(json)
            statusMessage = "Imported \(count) account(s)!"
            dismiss()
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private static func decodeLegacyV1ImportUri(_ uri: String) -> String? {
        guard let comps = URLComponents(string: uri),
              comps.scheme?.lowercased() == "burnmail",
              let items = comps.queryItems,
              let d = items.first(where: { $0.name == "d" || $0.name == "data" })?.value,
              !d.isEmpty else {
            return nil
        }
        // Only treat as v1 Base64URL JSON when not a v2 chunked frame (`k=` / `i=` / `n=` absent or `v=1`)
        let isV2 = items.contains(where: { $0.name == "v" && $0.value == "2" }) || items.contains(where: { $0.name == "n" })
        if isV2 { return nil }

        var b64 = d.replacingOccurrences(of: "-", with: "+").replacingOccurrences(of: "_", with: "/")
        let rem = b64.count % 4
        if rem != 0 { b64 += String(repeating: "=", count: 4 - rem) }
        guard let data = Data(base64Encoded: b64),
              let str = String(data: data, encoding: .utf8),
              str.trimmingCharacters(in: .whitespacesAndNewlines).hasPrefix("{") else {
            return nil
        }
        return str
    }
}
