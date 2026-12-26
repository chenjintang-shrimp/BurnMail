import SwiftUI
import UniformTypeIdentifiers

public struct ComposeView: View {
    public let initialDraft: LocalDraftItem?
    public let replyTo: MailMessageDetail?

    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.dismiss) private var dismiss
    @Environment(\.colorScheme) private var colorScheme

    @State private var draftId: String = ""
    @State private var selectedAccountId: String = ""
    @State private var toField: String = ""
    @State private var ccField: String = ""
    @State private var subjectField: String = ""
    @State private var bodyField: String = ""
    @State private var format: ComposeFormat = .markdown
    @State private var showPreview: Bool = false
    @State private var previewOutput: CompiledPreviewOutput = CompiledPreviewOutput(html: "", plainText: "", inlineImages: [:])
    @State private var previewError: String?
    @State private var attachments: [ComposeAttachment] = []
    @State private var showingFileImporter: Bool = false
    @State private var isSending: Bool = false

    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public init(initialDraft: LocalDraftItem? = nil, replyTo: MailMessageDetail? = nil) {
        self.initialDraft = initialDraft
        self.replyTo = replyTo
    }

    public var body: some View {
        NavigationStack {
            ZStack {
                #if os(macOS)
                Color(nsColor: .windowBackgroundColor).ignoresSafeArea()
                #else
                Color(uiColor: .systemGroupedBackground).ignoresSafeArea()
                #endif

                VStack(spacing: 12) {
                    // Mode & format header controls
                    HStack(spacing: 10) {
                        Picker("Mode", selection: $showPreview) {
                            Text("Write").tag(false)
                            Text("Preview").tag(true)
                        }
                        .labelsHidden()
                        .pickerStyle(.segmented)
                        .frame(maxWidth: 180)

                        Spacer()

                        Picker("Format", selection: $format) {
                            ForEach(ComposeFormat.allCases) { f in
                                Text(f.label).tag(f)
                            }
                        }
                        .labelsHidden()
                        .pickerStyle(.menu)
                    }
                    .padding(.horizontal, 16)
                    .padding(.top, 6)

                    // Envelope fields card
                    VStack(spacing: 0) {
                        if app.accounts.count > 1 {
                            HStack {
                                Text("From")
                                    .font(.subheadline)
                                    .foregroundStyle(.secondary)
                                    .frame(width: 58, alignment: .leading)
                                Picker("From", selection: $selectedAccountId) {
                                    ForEach(app.accounts) { acc in
                                        Text(acc.email).tag(acc.id)
                                    }
                                }
                                .labelsHidden()
                                Spacer()
                            }
                            .padding(.horizontal, 14)
                            .padding(.vertical, 8)
                            Divider().padding(.leading, 14)
                        }

                        composeFieldRow(label: "To", text: $toField, placeholder: "recipient@example.com")
                        Divider().padding(.leading, 14)
                        composeFieldRow(label: "Cc", text: $ccField, placeholder: "Optional")
                        Divider().padding(.leading, 14)
                        composeFieldRow(label: "Subject", text: $subjectField, placeholder: "Subject")
                    }
                    .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).rowCornerRadius, style: .continuous), classicMaterial: .regularMaterial)
                    .padding(.horizontal, 16)

                    // Attachments strip
                    if !attachments.isEmpty {
                        ScrollView(.horizontal, showsIndicators: false) {
                            HStack(spacing: 8) {
                                ForEach(attachments) { att in
                                    HStack(spacing: 6) {
                                        Image(systemName: "paperclip").foregroundStyle(accent)
                                        Text("\(att.filename) (\(att.formattedSize))")
                                            .font(.caption)
                                            .lineLimit(1)
                                        Button {
                                            attachments.removeAll { $0.id == att.id }
                                        } label: {
                                            Image(systemName: "xmark.circle.fill")
                                                .foregroundStyle(.secondary)
                                        }
                                        .buttonStyle(.plain)
                                    }
                                    .padding(.horizontal, 10)
                                    .padding(.vertical, 6)
                                    .eraSurface(era, in: Capsule(), classicMaterial: .regularMaterial)
                                }
                            }
                            .padding(.horizontal, 16)
                        }
                    }

                    // Body editor or live Zero-WebView CoreGraphics preview
                    if showPreview {
                        ScrollView {
                            VStack(alignment: .leading, spacing: 8) {
                                if let err = previewError {
                                    Text(err)
                                        .font(.caption)
                                        .foregroundStyle(.red)
                                        .padding(12)
                                }
                                HtmlEmailCanvasView(
                                    html: previewOutput.html,
                                    plainFallback: bodyField,
                                    inlineImages: previewOutput.inlineImages,
                                    loadRemoteImages: true
                                )
                                .padding(14)
                            }
                            .frame(maxWidth: .infinity, alignment: .leading)
                        }
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).rowCornerRadius, style: .continuous), classicMaterial: .regularMaterial)
                        .padding(.horizontal, 16)
                    } else {
                        VStack(spacing: 0) {
                            TextEditor(text: $bodyField)
                                .font(.system(.body, design: format == .plain ? .default : .monospaced))
                                .scrollContentBackground(.hidden)
                                .padding(10)

                            Divider().opacity(0.4)

                            // Quick Markdown / LaTeX / Typst syntax toolbar
                            ScrollView(.horizontal, showsIndicators: false) {
                                HStack(spacing: 6) {
                                    ForEach(snippetButtons, id: \.0) { label, snippet in
                                        Button(label) {
                                            bodyField.append(snippet)
                                        }
                                        .font(.caption.monospaced().weight(.medium))
                                        .padding(.horizontal, 10)
                                        .padding(.vertical, 5)
                                        .background(Color.primary.opacity(0.07), in: Capsule())
                                        .buttonStyle(.plain)
                                    }
                                }
                                .padding(.horizontal, 10)
                                .padding(.vertical, 7)
                            }
                        }
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).rowCornerRadius, style: .continuous), classicMaterial: .regularMaterial)
                        .padding(.horizontal, 16)
                    }
                }
                .padding(.bottom, 12)
            }
            .navigationTitle(replyTo != nil ? "Reply" : "New Message")
            #if !os(macOS)
            .navigationBarTitleDisplayMode(.inline)
            #endif
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") { dismiss() }
                }
                .eraToolbarChrome(era)

                ToolbarItemGroup(placement: .primaryAction) {
                    Button {
                        showingFileImporter = true
                    } label: {
                        Image(systemName: "paperclip")
                    }
                    .help("Attach File")

                    Button {
                        saveOfflineDraft()
                    } label: {
                        Image(systemName: "tray.and.arrow.down")
                    }
                    .help("Save Offline Draft")

                    Button {
                        sendMail()
                    } label: {
                        if isSending {
                            ProgressView().controlSize(.small)
                        } else {
                            Label("Send", systemImage: "paperplane.fill")
                        }
                    }
                    .disabled(isSending || toField.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
                }
                .eraToolbarChrome(era)
            }
            .fileImporter(isPresented: $showingFileImporter, allowedContentTypes: [.item], allowsMultipleSelection: true) { result in
                if case .success(let urls) = result {
                    for url in urls {
                        let accessed = url.startAccessingSecurityScopedResource()
                        defer { if accessed { url.stopAccessingSecurityScopedResource() } }
                        if let data = try? Data(contentsOf: url) {
                            let mime = UTType(filenameExtension: url.pathExtension)?.preferredMIMEType ?? "application/octet-stream"
                            attachments.append(ComposeAttachment(filename: url.lastPathComponent, mimeType: mime, data: data))
                        }
                    }
                }
            }
            .onAppear(perform: populateInitialValues)
            .onChange(of: showPreview) { _, previewing in
                if previewing { compilePreview() }
            }
            .onChange(of: format) { _, _ in
                if showPreview { compilePreview() }
            }
        }
        #if os(macOS)
        .frame(minWidth: 640, minHeight: 540)
        #endif
    }

    private func composeFieldRow(label: String, text: Binding<String>, placeholder: String) -> some View {
        HStack(spacing: 8) {
            Text(label)
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .frame(width: 58, alignment: .leading)
            TextField(placeholder, text: text)
                .textFieldStyle(.plain)
                #if !os(macOS)
                .textInputAutocapitalization(.never)
                #endif
                .autocorrectionDisabled()
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 10)
    }

    private var snippetButtons: [(String, String)] {
        switch format {
        case .markdown:
            return [("# H1", "\n# "), ("**B**", "**bold**"), ("`code`", "`code`"), ("$math$", "$e^{i\\pi}+1=0$"), ("$$eq$$", "\n$$\n\\frac{a}{b}\n$$\n"), ("> Tip", "\n> [!TIP]\n> ")]
        case .typst:
            return [("= H1", "\n= "), ("*B*", "*bold*"), ("$math$", "$ sum_(k=1)^n k $"), ("#code", "```\n\n```"), ("#quote", "#quote[]")]
        case .plain:
            return [("—", " — "), ("• ", "\n• ")]
        }
    }

    private func populateInitialValues() {
        selectedAccountId = app.accounts.first?.id ?? ""
        if let d = initialDraft {
            draftId = d.id
            if !d.accountId.isEmpty { selectedAccountId = d.accountId }
            toField = d.to
            ccField = d.cc
            subjectField = d.subject
            bodyField = d.body
            format = d.format
            attachments = d.attachments
        } else if let r = replyTo {
            selectedAccountId = r.summary.accountId
            toField = r.summary.from.email
            subjectField = r.summary.subject.lowercased().hasPrefix("re:") ? r.summary.subject : "Re: \(r.summary.subject)"
            bodyField = "\n\n> On \(r.summary.formattedShortDate), \(r.summary.from.shortName) wrote:\n> \(r.summary.snippet)"
        }
    }

    private func compilePreview() {
        previewError = nil
        guard let core = app.core else { return }
        let isDark = colorScheme == .dark
        do {
            switch format {
            case .markdown:
                previewOutput = try core.compileMarkdown(bodyField, darkTheme: isDark)
            case .typst:
                previewOutput = try core.compileTypst(bodyField, darkTheme: isDark)
            case .plain:
                previewOutput = CompiledPreviewOutput(html: "", plainText: bodyField, inlineImages: [:])
            }
        } catch {
            previewError = error.localizedDescription
            previewOutput = CompiledPreviewOutput(html: "", plainText: bodyField, inlineImages: [:])
        }
    }

    private func saveOfflineDraft() {
        let draft = LocalDraftItem(
            id: draftId,
            accountId: selectedAccountId,
            to: toField,
            cc: ccField,
            bcc: "",
            subject: subjectField,
            body: bodyField,
            format: format,
            inReplyTo: replyTo?.summary.messageId ?? "",
            references: "",
            updatedMs: Int64(Date().timeIntervalSince1970 * 1000),
            attachments: attachments
        )
        app.saveDraft(draft)
        dismiss()
    }

    private func sendMail() {
        if app.isDemoMode {
            app.showStatus("Demo send simulated to \(toField)")
            dismiss()
            return
        }
        guard let core = app.core, !selectedAccountId.isEmpty else {
            app.errorBanner = "Please add an email account first."
            return
        }
        isSending = true
        let toList = toField.split(separator: ",").map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
        let ccList = ccField.split(separator: ",").map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
        let compiled: CompiledPreviewOutput
        switch format {
        case .markdown:
            compiled = (try? core.compileMarkdown(bodyField, darkTheme: false)) ?? CompiledPreviewOutput(html: "", plainText: bodyField, inlineImages: [:])
        case .typst:
            compiled = (try? core.compileTypst(bodyField, darkTheme: false)) ?? CompiledPreviewOutput(html: "", plainText: bodyField, inlineImages: [:])
        case .plain:
            compiled = CompiledPreviewOutput(html: "", plainText: bodyField, inlineImages: [:])
        }

        let accId = selectedAccountId
        let subj = subjectField
        let inReply = replyTo?.summary.messageId ?? ""
        let atts = attachments
        let dId = draftId

        Task.detached {
            do {
                try core.sendMessage(
                    accountId: accId,
                    toEmails: toList,
                    ccEmails: ccList,
                    subject: subj,
                    bodyPlain: compiled.plainText,
                    bodyHtml: compiled.html,
                    inReplyTo: inReply,
                    attachments: atts,
                    inlineAssets: compiled.inlineImages
                )
                if !dId.isEmpty {
                    try? core.deleteLocalDraft(id: dId)
                }
                await MainActor.run {
                    isSending = false
                    app.reloadLocalDrafts()
                    app.showStatus("Message sent!")
                    dismiss()
                }
            } catch {
                await MainActor.run {
                    isSending = false
                    app.errorBanner = error.localizedDescription
                }
            }
        }
    }
}
