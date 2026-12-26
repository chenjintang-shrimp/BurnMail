import SwiftUI
import UniformTypeIdentifiers
#if os(macOS)
import AppKit
#else
import UIKit
#endif

public struct MessageDetailView: View {
    public let summary: MailMessageSummary
    @EnvironmentObject private var app: BurnMailAppState
    @State private var downloadingPartId: String?

    @Environment(\.colorScheme) private var colorScheme
    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }
    private var readerContentFill: Color {
        #if os(macOS)
        return Color(nsColor: .controlBackgroundColor).opacity(era == .liquidGlass ? 0.88 : 1.0)
        #else
        return colorScheme == .dark
            ? Color(uiColor: .secondarySystemGroupedBackground).opacity(era == .liquidGlass ? 0.86 : 1.0)
            : Color.white.opacity(era == .liquidGlass ? 0.90 : 1.0)
        #endif
    }

    private var detail: MailMessageDetail? {
        if app.selectedDetail?.summary.id == summary.id {
            return app.selectedDetail
        }
        return nil
    }

    public var body: some View {
        ZStack(alignment: .bottom) {
            EraCanvasBackdrop(era: era, accent: accent)

            ScrollView {
                VStack(alignment: .leading, spacing: 16) {
                    headerCard

                    if let detail, !detail.attachments.filter({ !$0.isInline }).isEmpty {
                        attachmentsBar(detail.attachments.filter { !$0.isInline })
                    }

                    // Native Zero-WebView CoreGraphics HTML Body Card
                    VStack(alignment: .leading, spacing: 0) {
                        if app.isLoadingDetail && detail == nil {
                            HStack(spacing: 10) {
                                ProgressView()
                                Text("Loading message…")
                                    .foregroundStyle(.secondary)
                            }
                            .frame(maxWidth: .infinity, minHeight: 140)
                        } else if let detail {
                            HtmlEmailCanvasView(
                                html: detail.bodyHtml,
                                plainFallback: detail.bodyPlain,
                                inlineImages: detail.inlineImages,
                                loadRemoteImages: app.settings.loadRemoteImages
                            )
                            .padding(era == .liquidGlass ? 18 : 16)
                        } else {
                            Text(summary.snippet)
                                .padding(18)
                        }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(
                        readerContentFill,
                        in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous)
                    )
                    .overlay(
                        RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous)
                            .strokeBorder(Color.primary.opacity(0.08), lineWidth: 0.6)
                    )
                }
                .padding(.horizontal, 16)
                .padding(.top, 12)
                .padding(.bottom, 92)
            }

            // Floating Liquid Glass or Classic iOS 18 action bar
            readerActionBar
        }
        .navigationTitle("")
        #if !os(macOS)
        .navigationBarTitleDisplayMode(.inline)
        #endif
        .onAppear {
            if app.selectedDetail?.summary.id != summary.id {
                app.selectMessage(summary)
            }
        }
    }

    private var headerCard: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(alignment: .top) {
                Text(summary.subject.isEmpty ? "(No Subject)" : summary.subject)
                    .font(.title3.bold())
                    .fixedSize(horizontal: false, vertical: true)
                Spacer()
                if summary.isFlagged {
                    Image(systemName: "flag.fill")
                        .foregroundStyle(.orange)
                }
            }

            HStack(spacing: 10) {
                Circle()
                    .fill(accent.gradient)
                    .frame(width: 36, height: 36)
                    .overlay(
                        Text(String(summary.from.shortName.prefix(1)).uppercased())
                            .font(.subheadline.bold())
                            .foregroundStyle(.white)
                    )

                VStack(alignment: .leading, spacing: 2) {
                    Text(summary.from.shortName)
                        .font(.subheadline.weight(.semibold))
                    Text(summary.from.email)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }

                Spacer()

                Text(summary.date.formatted(date: .abbreviated, time: .shortened))
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }

            if !summary.to.isEmpty {
                Text("To: \(summary.to.map(\.formatted).joined(separator: ", "))")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(2)
            }
        }
        .padding(16)
        .eraSurface(
            era,
            in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous),
            classicMaterial: .regularMaterial
        )
    }

    private func attachmentsBar(_ attachments: [MailAttachmentMeta]) -> some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 10) {
                ForEach(attachments) { att in
                    Button {
                        downloadAttachment(att)
                    } label: {
                        HStack(spacing: 8) {
                            if downloadingPartId == att.partId {
                                ProgressView().controlSize(.small)
                            } else {
                                Image(systemName: iconForMime(att.mimeType))
                                    .foregroundStyle(accent)
                            }
                            VStack(alignment: .leading, spacing: 1) {
                                Text(att.filename.isEmpty ? "attachment" : att.filename)
                                    .font(.caption.weight(.semibold))
                                    .lineLimit(1)
                                Text(att.formattedSize)
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                            }
                            Image(systemName: "arrow.down.circle")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        .padding(.horizontal, 12)
                        .padding(.vertical, 8)
                    }
                    .buttonStyle(.plain)
                    .eraSurface(
                        era,
                        in: RoundedRectangle(cornerRadius: era == .liquidGlass ? 16 : 10, style: .continuous),
                        interactive: true,
                        classicMaterial: .regularMaterial
                    )
                }
            }
        }
    }

    @ViewBuilder
    private var readerActionBar: some View {
        if era == .liquidGlass {
            EraGlassCluster(era: .liquidGlass, spacing: 10) {
                HStack(spacing: 12) {
                    Button {
                        app.toggleFlag(summary)
                    } label: {
                        Image(systemName: summary.isFlagged ? "flag.fill" : "flag")
                            .foregroundStyle(summary.isFlagged ? .orange : .primary)
                            .frame(width: 44, height: 44)
                    }
                    .buttonStyle(.plain)
                    .eraSurface(.liquidGlass, in: Circle(), interactive: true)

                    Button {
                        app.toggleRead(summary)
                    } label: {
                        Image(systemName: summary.isRead ? "envelope.badge" : "envelope.open")
                            .frame(width: 44, height: 44)
                    }
                    .buttonStyle(.plain)
                    .eraSurface(.liquidGlass, in: Circle(), interactive: true)

                    Button {
                        app.activeSheet = .compose(draft: nil, replyTo: detail)
                    } label: {
                        Label("Reply", systemImage: "arrowshape.turn.up.left.fill")
                            .font(.subheadline.weight(.semibold))
                            .foregroundStyle(.white)
                            .padding(.horizontal, 20)
                            .frame(height: 44)
                    }
                    .buttonStyle(.plain)
                    .eraSurface(.liquidGlass, in: Capsule(), tint: accent.opacity(0.88), interactive: true)
                }
            }
            .padding(.bottom, 12)
        } else {
            VStack(spacing: 0) {
                Divider()
                HStack {
                    Button {
                        app.toggleFlag(summary)
                    } label: {
                        Image(systemName: summary.isFlagged ? "flag.fill" : "flag")
                            .foregroundStyle(summary.isFlagged ? .orange : accent)
                    }
                    Spacer()
                    Button {
                        app.toggleRead(summary)
                    } label: {
                        Image(systemName: summary.isRead ? "envelope.badge" : "envelope.open")
                            .foregroundStyle(accent)
                    }
                    Spacer()
                    Button {
                        app.activeSheet = .compose(draft: nil, replyTo: detail)
                    } label: {
                        Label("Reply", systemImage: "arrowshape.turn.up.left")
                            .foregroundStyle(accent)
                    }
                }
                .font(.system(size: 17))
                .padding(.horizontal, 26)
                .padding(.vertical, 11)
                .background(.bar)
            }
        }
    }

    private func iconForMime(_ mime: String) -> String {
        let lower = mime.lowercased()
        if lower.contains("pdf") { return "doc.richtext" }
        if lower.contains("image") { return "photo" }
        if lower.contains("zip") || lower.contains("archive") { return "doc.zipper" }
        return "doc.fill"
    }

    private func downloadAttachment(_ att: MailAttachmentMeta) {
        if app.isDemoMode {
            app.showStatus("Demo attachment: \(att.filename) (\(att.formattedSize))")
            return
        }
        guard let core = app.core else { return }
        downloadingPartId = att.partId
        Task.detached {
            do {
                let data = try core.fetchAttachment(
                    accountId: summary.accountId,
                    folderId: summary.folderId,
                    uid: summary.uid,
                    partId: att.partId
                )
                await MainActor.run {
                    downloadingPartId = nil
                    saveDownloadedFile(name: att.filename.isEmpty ? "attachment.bin" : att.filename, data: data)
                }
            } catch {
                await MainActor.run {
                    downloadingPartId = nil
                    app.errorBanner = error.localizedDescription
                }
            }
        }
    }

    private func saveDownloadedFile(name: String, data: Data) {
        #if os(macOS)
        let panel = NSSavePanel()
        panel.nameFieldStringValue = name
        if panel.runModal() == .OK, let url = panel.url {
            try? data.write(to: url)
            app.showStatus("Saved \(name)")
        }
        #else
        let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first ?? FileManager.default.temporaryDirectory
        let url = docs.appendingPathComponent(name)
        try? data.write(to: url)
        app.showStatus("Saved \(name) to Documents")
        #endif
    }
}
