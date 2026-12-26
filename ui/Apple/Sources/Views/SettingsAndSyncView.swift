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

// MARK: - Settings & Apple Era Picker

public struct SettingsAndSyncView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss

    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public init() {}

    public var body: some View {
        NavigationStack {
            ZStack {
                EraCanvasBackdrop(era: era, accent: accent)

                ScrollView {
                    VStack(alignment: .leading, spacing: 20) {
                        eraPickerSection
                        appearanceSection
                        accountsSection
                        syncTransferSection
                        behaviorSection
                    }
                    .padding(16)
                    .padding(.bottom, 24)
                }
            }
            .navigationTitle("Settings")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                        .fontWeight(.semibold)
                }
            }
        }
        #if os(macOS)
        .frame(minWidth: 580, minHeight: 620)
        #endif
    }

    private var eraPickerSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            Label("Apple Design Era", systemImage: "sparkles")
                .font(.headline)

            HStack(spacing: 12) {
                ForEach(AppleDesignEra.allCases) { option in
                    let selected = app.settings.era == option
                    Button {
                        withAnimation(.spring(response: 0.35, dampingFraction: 0.82)) {
                            app.updateSettings { $0.era = option }
                        }
                    } label: {
                        VStack(alignment: .leading, spacing: 10) {
                            HStack {
                                EraAppIconBadge(era: option, size: 48)
                                Spacer()
                                Image(systemName: selected ? "checkmark.circle.fill" : "circle")
                                    .font(.title3)
                                    .foregroundStyle(selected ? accent : .secondary.opacity(0.5))
                            }

                            VStack(alignment: .leading, spacing: 2) {
                                Text(option.title)
                                    .font(.headline)
                                    .foregroundStyle(.primary)
                                Text(option.subtitle)
                                    .font(.caption.weight(.medium))
                                    .foregroundStyle(selected ? accent : .secondary)
                            }

                            Text(option.descriptionText)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .fixedSize(horizontal: false, vertical: true)
                                .multilineTextAlignment(.leading)
                        }
                        .padding(14)
                        .frame(maxWidth: .infinity, alignment: .leading)
                    }
                    .buttonStyle(.plain)
                    .eraSurface(
                        option,
                        in: RoundedRectangle(cornerRadius: option == .liquidGlass ? 22 : 13, style: .continuous),
                        tint: selected ? accent.opacity(0.14) : nil,
                        interactive: true,
                        classicMaterial: .regularMaterial
                    )
                    .overlay(
                        RoundedRectangle(cornerRadius: option == .liquidGlass ? 22 : 13, style: .continuous)
                            .strokeBorder(selected ? accent : Color.clear, lineWidth: 2)
                    )
                }
            }
        }
    }

    private var appearanceSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Label("Appearance", systemImage: "paintbrush.fill")
                .font(.headline)

            VStack(spacing: 14) {
                HStack {
                    Text("Theme")
                        .font(.subheadline)
                    Spacer()
                    Picker("Theme", selection: Binding(
                        get: { app.settings.themeMode },
                        set: { val in app.updateSettings { $0.themeMode = val } }
                    )) {
                        ForEach(AppleThemeMode.allCases) { mode in
                            Text(mode.title).tag(mode)
                        }
                    }
                    .pickerStyle(.segmented)
                    .frame(maxWidth: 220)
                }

                Divider()

                VStack(alignment: .leading, spacing: 8) {
                    Text("Accent Tint")
                        .font(.subheadline)
                    HStack(spacing: 12) {
                        ForEach(AppleAccentChoice.allCases) { choice in
                            let active = app.settings.accent == choice
                            Button {
                                app.updateSettings { $0.accent = choice }
                            } label: {
                                Circle()
                                    .fill(choice.color.gradient)
                                    .frame(width: 28, height: 28)
                                    .overlay(
                                        Circle()
                                            .strokeBorder(Color.white, lineWidth: active ? 2.5 : 0)
                                    )
                                    .overlay(
                                        Circle()
                                            .strokeBorder(choice.color, lineWidth: active ? 2 : 0)
                                            .padding(-3)
                                    )
                            }
                            .buttonStyle(.plain)
                            .help(choice.title)
                        }
                        Spacer()
                    }
                }
            }
            .padding(14)
            .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
        }
    }

    private var accountsSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Label("Connected Accounts", systemImage: "person.crop.circle")
                    .font(.headline)
                Spacer()
                Button {
                    app.activeSheet = .addAccount
                } label: {
                    Label("Add", systemImage: "plus")
                        .font(.subheadline.weight(.semibold))
                }
                .eraProminentButton(era, accent: accent)
            }

            VStack(spacing: 0) {
                if app.accounts.isEmpty {
                    Text("No email accounts connected yet.")
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .padding(14)
                } else {
                    ForEach(Array(app.accounts.enumerated()), id: \.element.id) { idx, acc in
                        HStack(spacing: 12) {
                            Image(systemName: acc.authKind == .oauth2 ? "checkmark.shield.fill" : "envelope.fill")
                                .foregroundStyle(accent)
                                .font(.title3)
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
                                    .foregroundStyle(.red)
                            }
                            .buttonStyle(.plain)
                        }
                        .padding(14)
                        if idx < app.accounts.count - 1 {
                            Divider().padding(.leading, 44)
                        }
                    }
                }
            }
            .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
        }
    }

    private var syncTransferSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Label("burnmail:// Device Sync & QR", systemImage: "qrcode")
                .font(.headline)

            VStack(alignment: .leading, spacing: 10) {
                Text("Transfer accounts, OAuth tokens, and preferences across Windows, Linux, Android, macOS, and iOS using one-time LAN AES-256-GCM pairing or PIN-encrypted multi-part QR codes.")
                    .font(.caption)
                    .foregroundStyle(.secondary)

                HStack(spacing: 10) {
                    Button {
                        app.activeSheet = .configSyncExport
                    } label: {
                        Label("Export / Pair QR", systemImage: "qrcode")
                            .frame(maxWidth: .infinity)
                    }
                    .eraProminentButton(era, accent: accent)

                    Button {
                        app.activeSheet = .configSyncImport(initialUri: nil)
                    } label: {
                        Label("Import URI / QR", systemImage: "square.and.arrow.down")
                            .frame(maxWidth: .infinity)
                    }
                    .eraSecondaryButton(era)
                }
            }
            .padding(14)
            .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
        }
    }

    private var behaviorSection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Label("Sync & Notifications", systemImage: "bell.badge")
                .font(.headline)

            VStack(spacing: 12) {
                HStack {
                    Text("Auto-Refresh Inbox")
                        .font(.subheadline)
                    Spacer()
                    Picker("Interval", selection: Binding(
                        get: { app.settings.autoRefreshMinutes },
                        set: { val in app.updateSettings { $0.autoRefreshMinutes = val } }
                    )) {
                        Text("Off").tag(0)
                        Text("5 min").tag(5)
                        Text("15 min").tag(15)
                        Text("30 min").tag(30)
                        Text("60 min").tag(60)
                    }
                    .pickerStyle(.menu)
                }

                Divider()

                Toggle("Real-Time IMAP IDLE Push", isOn: Binding(
                    get: { app.settings.imapIdleEnabled },
                    set: { val in app.updateSettings { $0.imapIdleEnabled = val } }
                ))

                Divider()

                Toggle("New Mail Notifications", isOn: Binding(
                    get: { app.settings.notificationsEnabled },
                    set: { val in app.updateSettings { $0.notificationsEnabled = val } }
                ))

                Divider()

                Toggle("Load Remote HTML Images", isOn: Binding(
                    get: { app.settings.loadRemoteImages },
                    set: { val in app.updateSettings { $0.loadRemoteImages = val } }
                ))
            }
            .padding(14)
            .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
        }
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

    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        NavigationStack {
            ZStack {
                EraCanvasBackdrop(era: era, accent: accent)

                ScrollView {
                    VStack(alignment: .leading, spacing: 18) {
                        VStack(alignment: .leading, spacing: 10) {
                            Text("Quick Sign In")
                                .font(.headline)
                            Button {
                                startOutlookOAuth()
                            } label: {
                                HStack {
                                    Image(systemName: "person.badge.key.fill")
                                    Text("Sign in with Outlook (OAuth 2.0 PKCE)")
                                        .fontWeight(.semibold)
                                    Spacer()
                                    if isWorking { ProgressView().controlSize(.small) }
                                }
                                .padding(.vertical, 6)
                            }
                            .eraProminentButton(era, accent: .blue)
                            .disabled(isWorking)
                        }
                        .padding(14)
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)

                        VStack(alignment: .leading, spacing: 12) {
                            Text("Manual IMAP / SMTP")
                                .font(.headline)
                            TextField("Email address", text: $email)
                                .textFieldStyle(.roundedBorder)
                            TextField("Display name (optional)", text: $displayName)
                                .textFieldStyle(.roundedBorder)
                            SecureField("Password / App Password", text: $password)
                                .textFieldStyle(.roundedBorder)

                            HStack {
                                TextField("IMAP Host (e.g. imap.larksuite.com)", text: $imapHost)
                                    .textFieldStyle(.roundedBorder)
                                TextField("Port", text: $imapPort)
                                    .textFieldStyle(.roundedBorder)
                                    .frame(width: 72)
                            }
                            HStack {
                                TextField("SMTP Host (e.g. smtp.larksuite.com)", text: $smtpHost)
                                    .textFieldStyle(.roundedBorder)
                                TextField("Port", text: $smtpPort)
                                    .textFieldStyle(.roundedBorder)
                                    .frame(width: 72)
                            }

                            if let err = errorMsg {
                                Text(err).font(.caption).foregroundStyle(.red)
                            }

                            Button {
                                saveManualAccount()
                            } label: {
                                Text("Save & Sync Account")
                                    .frame(maxWidth: .infinity)
                            }
                            .eraProminentButton(era, accent: accent)
                            .disabled(email.isEmpty || imapHost.isEmpty || smtpHost.isEmpty)
                        }
                        .padding(14)
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
                    }
                    .padding(16)
                }
            }
            .navigationTitle("Add Account")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
            }
        }
        #if os(macOS)
        .frame(minWidth: 460, minHeight: 500)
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
        .background(Color.white, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
        .shadow(color: .black.opacity(0.10), radius: 8, y: 3)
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
    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        NavigationStack {
            ZStack {
                EraCanvasBackdrop(era: era, accent: accent)

                ScrollView {
                    VStack(spacing: 16) {
                        Picker("Transfer Mode", selection: $mode) {
                            ForEach(ExportMode.allCases) { m in
                                Text(m.rawValue).tag(m)
                            }
                        }
                        .pickerStyle(.segmented)

                        if mode == .lanOneTime {
                            lanExportCard
                        } else {
                            offlineExportCard
                        }

                        if let err = errorMsg {
                            Text(err).font(.caption).foregroundStyle(.red)
                        }
                    }
                    .padding(18)
                }
            }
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

    private var lanExportCard: some View {
        VStack(spacing: 14) {
            HStack(spacing: 8) {
                Image(systemName: lanDelivered ? "checkmark.seal.fill" : "lock.shield.fill")
                    .foregroundStyle(lanDelivered ? .green : accent)
                Text(lanDelivered ? "Delivered & Wiped!" : "AES-256-GCM One-Time Pairing (\(lanRemaining)s)")
                    .font(.subheadline.weight(.semibold))
            }

            if !lanUri.isEmpty {
                NativeQrCodeView(payload: lanUri)
                    .frame(width: 230, height: 230)
            }

            Text("Zero credentials are stored in this QR code. Your receiving device fetches the AES-256-GCM ciphertext once over LAN, then memory is wiped automatically.")
                .font(.caption)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)

            HStack(spacing: 10) {
                Button {
                    copyToClipboard(lanUri)
                    app.showStatus("Copied burnmail://pair URI")
                } label: {
                    Label("Copy URI", systemImage: "doc.on.doc")
                }
                .eraSecondaryButton(era)

                Button {
                    startLanSession()
                } label: {
                    Label("Regenerate", systemImage: "arrow.clockwise")
                }
                .eraProminentButton(era, accent: accent)
            }
        }
        .padding(18)
        .frame(maxWidth: .infinity)
        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
    }

    private var offlineExportCard: some View {
        VStack(spacing: 14) {
            HStack {
                SecureField("Optional PIN (PBKDF2 + AES-256-GCM)", text: $offlinePin)
                    .textFieldStyle(.roundedBorder)
                Button("Encode") {
                    regenerateOfflineFrames()
                }
                .eraProminentButton(era, accent: accent)
            }

            if !offlineFrames.isEmpty {
                let idx = min(currentFrameIndex, offlineFrames.count - 1)
                NativeQrCodeView(payload: offlineFrames[idx])
                    .frame(width: 230, height: 230)

                HStack {
                    Button {
                        currentFrameIndex = max(0, currentFrameIndex - 1)
                    } label: {
                        Image(systemName: "chevron.left")
                    }
                    .disabled(currentFrameIndex == 0)
                    .eraSecondaryButton(era)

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
                    .eraSecondaryButton(era)
                }

                ProgressView(value: Double(idx + 1), total: Double(max(1, offlineFrames.count)))
                    .tint(accent)

                Button {
                    copyToClipboard(offlineFrames[idx])
                    app.showStatus("Copied QR frame \(idx + 1)/\(offlineFrames.count)")
                } label: {
                    Label("Copy Frame URI", systemImage: "doc.on.doc")
                }
                .eraSecondaryButton(era)
            }
        }
        .padding(18)
        .frame(maxWidth: .infinity)
        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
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

    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        NavigationStack {
            ZStack {
                EraCanvasBackdrop(era: era, accent: accent)

                VStack(alignment: .leading, spacing: 16) {
                    Text("Paste a `burnmail://pair?...` or `burnmail://import?...` URI (multi-part frames supported).")
                        .font(.subheadline)
                        .foregroundStyle(.secondary)

                    TextEditor(text: $uriInput)
                        .font(.system(.footnote, design: .monospaced))
                        .frame(minHeight: 100)
                        .scrollContentBackground(.hidden)
                        .padding(10)
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: 14, style: .continuous), classicMaterial: .regularMaterial)

                    SecureField("PIN (only if encrypted offline QR)", text: $pinInput)
                        .textFieldStyle(.roundedBorder)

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

                    HStack(spacing: 10) {
                        Button("Add Frame") {
                            addFrameOrImport(forceImport: false)
                        }
                        .eraSecondaryButton(era)
                        .disabled(uriInput.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)

                        Button {
                            addFrameOrImport(forceImport: true)
                        } label: {
                            if isWorking { ProgressView().controlSize(.small) } else { Text("Import Now") }
                        }
                        .eraProminentButton(era, accent: accent)
                        .disabled(isWorking)
                    }

                    Spacer()
                }
                .padding(18)
            }
            .navigationTitle("Import Configuration")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Close") { dismiss() }
                }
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
            let json = try core.decodeOfflineTransfer(frames: collectedFrames, pin: pinInput)
            let count = try app.applyImportedPayloadJson(json)
            statusMessage = "Imported \(count) account(s)!"
            dismiss()
        } catch {
            errorMessage = error.localizedDescription
        }
    }
}
