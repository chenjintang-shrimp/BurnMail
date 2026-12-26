import SwiftUI

public struct BurnMailRootView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.horizontalSizeClass) private var horizontalSizeClass
    @Namespace private var glassNS
    @State private var columnVisibility: NavigationSplitViewVisibility = .all
    @State private var showingMobileFolders = false
    @State private var mobilePath: [MailMessageSummary] = []

    public init() {}

    private var era: AppleDesignEra { app.settings.era }
    private var accent: Color { app.settings.accent.color }

    public var body: some View {
        Group {
            #if os(macOS)
            splitLayout
            #else
            if horizontalSizeClass == .regular {
                splitLayout
            } else {
                compactPhoneLayout
            }
            #endif
        }
        .tint(accent)
        .sheet(item: $app.activeSheet) { sheet in
            sheetView(for: sheet)
                .environmentObject(app)
                .preferredColorScheme(app.settings.themeMode.preferredColorScheme)
                .tint(accent)
        }
        .overlay(alignment: .top) {
            if let banner = app.errorBanner ?? app.statusBanner {
                toastPill(text: banner, isError: app.errorBanner != nil)
                    .padding(.top, 10)
                    .transition(.move(edge: .top).combined(with: .opacity))
            }
        }
        .animation(.spring(response: 0.36, dampingFraction: 0.84), value: app.settings.era)
        .animation(.spring(response: 0.32, dampingFraction: 0.85), value: app.statusBanner)
        .animation(.spring(response: 0.32, dampingFraction: 0.85), value: app.errorBanner)
    }

    // MARK: - 3-Column Split Layout (macOS & iPadOS)

    private var splitLayout: some View {
        NavigationSplitView(columnVisibility: $columnVisibility) {
            sidebarView
                .navigationSplitViewColumnWidth(min: 215, ideal: 245, max: 300)
        } content: {
            messageListColumn
                .navigationSplitViewColumnWidth(min: 300, ideal: 350, max: 440)
        } detail: {
            detailColumn
        }
        .navigationSplitViewStyle(.balanced)
        .background(EraCanvasBackdrop(era: era, accent: accent))
    }

    // MARK: - Compact iPhone Layout (Dual-Era: Liquid Glass vs iOS 18)

    #if !os(macOS)
    private var compactPhoneLayout: some View {
        NavigationStack(path: $mobilePath) {
            ZStack(alignment: .bottom) {
                EraCanvasBackdrop(era: era, accent: accent)

                VStack(spacing: 0) {
                    compactHeader
                    compactSearchAndFilter
                    if app.destination == .localDrafts {
                        localDraftsListContent
                    } else {
                        compactMessagesScrollList
                    }
                }

                // Era-defining bottom chrome!
                if era == .liquidGlass {
                    liquidGlassFloatingBottomDock
                        .padding(.horizontal, 16)
                        .padding(.bottom, 8)
                } else {
                    classicIOS18BottomToolbar
                }
            }
            .navigationBarHidden(true)
            .navigationDestination(for: MailMessageSummary.self) { summary in
                MessageDetailView(summary: summary)
                    .environmentObject(app)
            }
        }
        .onChange(of: app.selectedMessage) { _, newMsg in
            if let m = newMsg, mobilePath.last?.id != m.id {
                mobilePath = [m]
            }
        }
        .onAppear {
            if let m = app.selectedMessage, mobilePath.isEmpty {
                mobilePath = [m]
            }
        }
        .sheet(isPresented: $showingMobileFolders) {
            NavigationStack {
                sidebarView
                    .navigationTitle("Mailboxes")
                    .toolbar {
                        ToolbarItem(placement: .confirmationAction) {
                            Button("Done") { showingMobileFolders = false }
                        }
                    }
            }
            .presentationDetents([.medium, .large])
        }
    }

    private var compactHeader: some View {
        HStack(spacing: 12) {
            Button {
                showingMobileFolders = true
            } label: {
                Image(systemName: "line.3.horizontal")
                    .font(.system(size: 17, weight: .semibold))
                    .foregroundStyle(era == .liquidGlass ? Color.primary : accent)
                    .frame(width: 38, height: 38)
            }
            .buttonStyle(.plain)
            .modifier(HeaderButtonEraModifier(era: era))

            VStack(alignment: .leading, spacing: 2) {
                Text(currentDestinationTitle)
                    .font(.system(size: era == .liquidGlass ? 24 : 23, weight: .bold))
                    .lineLimit(1)
                    .minimumScaleFactor(0.82)

                HStack(spacing: 6) {
                    Text(subtitleSummary)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                    eraBadgeTag
                }
            }

            Spacer(minLength: 4)

            EraGlassCluster(era: era, spacing: 8) {
                HStack(spacing: era == .liquidGlass ? 8 : 4) {
                    Button {
                        app.syncAllAccounts()
                    } label: {
                        Image(systemName: app.isSyncing ? "arrow.triangle.2.circlepath.circle.fill" : "arrow.clockwise")
                            .font(.system(size: 15, weight: .semibold))
                            .foregroundStyle(era == .liquidGlass ? Color.primary : accent)
                            .frame(width: 36, height: 36)
                    }
                    .buttonStyle(.plain)
                    .modifier(HeaderButtonEraModifier(era: era))

                    Button {
                        app.activeSheet = .settings
                    } label: {
                        Image(systemName: "slider.horizontal.3")
                            .font(.system(size: 15, weight: .semibold))
                            .foregroundStyle(era == .liquidGlass ? Color.primary : accent)
                            .frame(width: 36, height: 36)
                    }
                    .buttonStyle(.plain)
                    .modifier(HeaderButtonEraModifier(era: era))
                }
            }
        }
        .padding(.horizontal, 16)
        .padding(.top, 10)
        .padding(.bottom, 8)
    }

    private var compactSearchAndFilter: some View {
        VStack(spacing: era == .liquidGlass ? 10 : 8) {
            // Search field
            HStack(spacing: 8) {
                Image(systemName: "magnifyingglass")
                    .foregroundStyle(.secondary)
                TextField("Search mail, senders, subjects", text: $app.searchText)
                    .textFieldStyle(.plain)
                    .autocorrectionDisabled()
                if !app.searchText.isEmpty {
                    Button {
                        app.searchText = ""
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .foregroundStyle(.secondary)
                    }
                    .buttonStyle(.plain)
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, era == .liquidGlass ? 11 : 9)
            .eraSurface(
                era,
                in: RoundedRectangle(cornerRadius: era == .liquidGlass ? 22 : 11, style: .continuous),
                interactive: false,
                classicMaterial: .regularMaterial
            )

            // Era-specific filter control
            if era == .liquidGlass {
                EraGlassCluster(era: .liquidGlass, spacing: 8) {
                    HStack(spacing: 8) {
                        ForEach(MessageFilter.allCases) { item in
                            let selected = app.filter == item
                            Button {
                                withAnimation(.spring(response: 0.3, dampingFraction: 0.8)) {
                                    app.filter = item
                                }
                            } label: {
                                HStack(spacing: 5) {
                                    if item == .unread {
                                        Circle()
                                            .fill(selected ? Color.white : accent)
                                            .frame(width: 6, height: 6)
                                    } else if item == .flagged {
                                        Image(systemName: "flag.fill")
                                            .font(.caption2)
                                    }
                                    Text(item.rawValue)
                                        .font(.subheadline.weight(selected ? .semibold : .medium))
                                }
                                .foregroundStyle(selected ? .white : .primary)
                                .padding(.horizontal, 15)
                                .padding(.vertical, 8)
                            }
                            .buttonStyle(.plain)
                            .eraSurface(
                                .liquidGlass,
                                in: Capsule(),
                                tint: selected ? accent.opacity(0.82) : nil,
                                interactive: true
                            )
                            .eraGlassId("filter-\(item.rawValue)", in: glassNS, era: .liquidGlass)
                        }
                        Spacer(minLength: 0)
                    }
                }
            } else {
                Picker("Filter", selection: $app.filter) {
                    ForEach(MessageFilter.allCases) { item in
                        Text(item.rawValue).tag(item)
                    }
                }
                .pickerStyle(.segmented)
            }
        }
        .padding(.horizontal, 16)
        .padding(.bottom, 10)
    }

    private var compactMessagesScrollList: some View {
        ScrollView {
            LazyVStack(spacing: era == .liquidGlass ? 10 : 0) {
                if app.filteredMessages.isEmpty {
                    emptyInboxCard
                        .padding(.top, 40)
                } else if era == .liquidGlass {
                    ForEach(app.filteredMessages) { msg in
                        Button {
                            app.selectMessage(msg)
                            mobilePath = [msg]
                        } label: {
                            MessageRowCard(message: msg, era: .liquidGlass, accent: accent, isSelected: false)
                        }
                        .buttonStyle(.plain)
                    }
                } else {
                    // Classic iOS 18 Inset Grouped list card
                    VStack(spacing: 0) {
                        ForEach(Array(app.filteredMessages.enumerated()), id: \.element.id) { idx, msg in
                            Button {
                                app.selectMessage(msg)
                                mobilePath = [msg]
                            } label: {
                                MessageRowCard(message: msg, era: .classic18Sonoma, accent: accent, isSelected: false)
                            }
                            .buttonStyle(.plain)
                            if idx < app.filteredMessages.count - 1 {
                                Divider().padding(.leading, 64)
                            }
                        }
                    }
                    .background(Color(uiColor: .secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 12, style: .continuous))
                }
            }
            .padding(.horizontal, 16)
            .padding(.top, 4)
            .padding(.bottom, era == .liquidGlass ? 92 : 68)
        }
        .refreshable {
            app.syncAllAccounts()
        }
    }

    /// Signature iOS 26 / Liquid Glass floating concentric capsule dock with optical refraction.
    private var liquidGlassFloatingBottomDock: some View {
        EraGlassCluster(era: .liquidGlass, spacing: 12) {
            HStack(spacing: 10) {
                HStack(spacing: 4) {
                    dockPillButton(
                        icon: "tray.full.fill",
                        label: "Inbox",
                        active: app.destination == .allInboxes
                    ) {
                        app.destination = .allInboxes
                        app.reloadMessages()
                    }
                    dockPillButton(
                        icon: "doc.text.fill",
                        label: "Drafts",
                        active: app.destination == .localDrafts
                    ) {
                        app.destination = .localDrafts
                        app.reloadLocalDrafts()
                    }
                    dockPillButton(
                        icon: "qrcode",
                        label: "Sync",
                        active: false
                    ) {
                        app.activeSheet = .configSyncExport
                    }
                }
                .padding(5)
                .eraSurface(.liquidGlass, in: Capsule(), interactive: true)
                .eraGlassId("dock-nav", in: glassNS, era: .liquidGlass)

                Spacer(minLength: 4)

                // Prominent floating Liquid Glass compose capsule
                Button {
                    app.activeSheet = .compose(draft: nil, replyTo: nil)
                } label: {
                    Image(systemName: "square.and.pencil")
                        .font(.system(size: 19, weight: .semibold))
                        .foregroundStyle(.white)
                        .frame(width: 54, height: 54)
                }
                .buttonStyle(.plain)
                .eraSurface(.liquidGlass, in: Circle(), tint: accent.opacity(0.88), interactive: true)
                .eraGlassId("dock-compose", in: glassNS, era: .liquidGlass)
            }
        }
    }

    private func dockPillButton(icon: String, label: String, active: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: icon)
                    .font(.system(size: 14, weight: .semibold))
                if active {
                    Text(label)
                        .font(.subheadline.weight(.semibold))
                }
            }
            .foregroundStyle(active ? accent : .primary)
            .padding(.horizontal, active ? 14 : 12)
            .padding(.vertical, 10)
            .background {
                if active {
                    Capsule().fill(accent.opacity(0.16))
                }
            }
        }
        .buttonStyle(.plain)
    }

    /// Signature Classic iOS 18 docked translucent Mail bottom toolbar.
    private var classicIOS18BottomToolbar: some View {
        VStack(spacing: 0) {
            Divider()
            HStack {
                Button {
                    app.activeSheet = .configSyncExport
                } label: {
                    Image(systemName: "qrcode")
                        .font(.system(size: 18))
                        .foregroundStyle(accent)
                }

                Spacer()

                VStack(spacing: 1) {
                    Text(app.isSyncing ? "Checking for Mail…" : "Updated Just Now")
                        .font(.caption2.weight(.semibold))
                    let unread = app.messages.filter { !$0.isRead }.count
                    Text("\(unread) Unread • \(app.localDrafts.count) Drafts")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }

                Spacer()

                Button {
                    app.activeSheet = .compose(draft: nil, replyTo: nil)
                } label: {
                    Image(systemName: "square.and.pencil")
                        .font(.system(size: 19))
                        .foregroundStyle(accent)
                }
            }
            .padding(.horizontal, 20)
            .padding(.top, 10)
            .padding(.bottom, 10)
            .background(.bar)
        }
    }
    #endif

    // MARK: - Sidebar (macOS / iPadOS / Mobile Sheet)

    private var sidebarView: some View {
        List(selection: Binding<SidebarDestination?>(
            get: { app.destination },
            set: { newVal in
                if let v = newVal {
                    app.destination = v
                    app.reloadMessages()
                    showingMobileFolders = false
                }
            }
        )) {
            Section {
                HStack(spacing: 10) {
                    EraAppIconBadge(era: era, size: 36)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("BurnMail")
                            .font(.headline)
                        Text(era.title)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                }
                .padding(.vertical, 4)
                .listRowBackground(Color.clear)
            }

            Section("Smart Mailboxes") {
                Label {
                    HStack {
                        Text("All Inboxes")
                        Spacer()
                        let unread = app.messages.filter { !$0.isRead }.count
                        if unread > 0 {
                            Text("\(unread)")
                                .font(.caption.weight(.semibold))
                                .padding(.horizontal, 7)
                                .padding(.vertical, 2)
                                .background(accent.opacity(0.16), in: Capsule())
                                .foregroundStyle(accent)
                        }
                    }
                } icon: {
                    Image(systemName: "tray.full.fill")
                        .foregroundStyle(accent)
                }
                .tag(SidebarDestination.allInboxes)

                Label {
                    HStack {
                        Text("Local Drafts")
                        Spacer()
                        if !app.localDrafts.isEmpty {
                            Text("\(app.localDrafts.count)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                    }
                } icon: {
                    Image(systemName: "doc.text.fill")
                        .foregroundStyle(.orange)
                }
                .tag(SidebarDestination.localDrafts)
            }

            ForEach(app.accounts) { account in
                Section(account.email) {
                    let folders = app.foldersByAccount[account.id] ?? [
                        MailFolder(accountId: account.id, folderId: "INBOX", displayName: "Inbox", role: .inbox, totalCount: 0, unreadCount: 0)
                    ]
                    ForEach(folders) { folder in
                        Label {
                            HStack {
                                Text(folder.displayName)
                                Spacer()
                                if folder.unreadCount > 0 {
                                    Text("\(folder.unreadCount)")
                                        .font(.caption.monospacedDigit())
                                        .foregroundStyle(.secondary)
                                }
                            }
                        } icon: {
                            Image(systemName: folder.role.systemImage)
                        }
                        .tag(SidebarDestination.folder(accountId: account.id, folderId: folder.folderId, title: folder.displayName))
                    }
                }
            }

            Section("Quick Actions") {
                Button {
                    showingMobileFolders = false
                    app.activeSheet = .configSyncExport
                } label: {
                    Label("Export / Pair QR", systemImage: "qrcode")
                }
                Button {
                    showingMobileFolders = false
                    app.activeSheet = .configSyncImport(initialUri: nil)
                } label: {
                    Label("Import burnmail://", systemImage: "qrcode.viewfinder")
                }
                Button {
                    showingMobileFolders = false
                    app.activeSheet = .settings
                } label: {
                    Label("Era & Preferences", systemImage: "sparkles")
                }
            }
        }
        .listStyle(.sidebar)
        .toolbar {
            ToolbarItem(placement: .primaryAction) {
                Button {
                    app.activeSheet = .compose(draft: nil, replyTo: nil)
                } label: {
                    Label("New Mail", systemImage: "square.and.pencil")
                }
            }
        }
    }

    // MARK: - Message List Column (macOS & iPadOS)

    private var messageListColumn: some View {
        VStack(spacing: 0) {
            VStack(spacing: 10) {
                HStack(alignment: .center, spacing: 8) {
                    VStack(alignment: .leading, spacing: 3) {
                        Text(currentDestinationTitle)
                            .font(.title2.bold())
                            .lineLimit(1)
                            .minimumScaleFactor(0.85)
                        HStack(spacing: 6) {
                            Text(subtitleSummary)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .lineLimit(1)
                            eraBadgeTag
                        }
                    }
                    Spacer(minLength: 4)
                    EraGlassCluster(era: era, spacing: 8) {
                        HStack(spacing: 6) {
                            Button {
                                app.syncAllAccounts()
                            } label: {
                                Image(systemName: "arrow.clockwise")
                                    .frame(width: 32, height: 32)
                            }
                            .buttonStyle(.plain)
                            .eraSurface(era, in: Circle(), interactive: true, classicMaterial: .regularMaterial)
                            .help("Sync Mail")

                            Button {
                                app.activeSheet = .compose(draft: nil, replyTo: nil)
                            } label: {
                                Image(systemName: "square.and.pencil")
                                    .foregroundStyle(.white)
                                    .frame(width: 34, height: 34)
                            }
                            .buttonStyle(.plain)
                            .eraSurface(era, in: Circle(), tint: accent.opacity(0.9), interactive: true)
                            .help("New Mail")
                        }
                    }
                }

                // Filter bar tailored per Apple era
                if era == .liquidGlass {
                    EraGlassCluster(era: .liquidGlass, spacing: 8) {
                        HStack(spacing: 6) {
                            ForEach(MessageFilter.allCases) { item in
                                let selected = app.filter == item
                                Button {
                                    withAnimation(.spring(response: 0.28, dampingFraction: 0.82)) {
                                        app.filter = item
                                    }
                                } label: {
                                    Text(item.rawValue)
                                        .font(.subheadline.weight(selected ? .semibold : .medium))
                                        .foregroundStyle(selected ? .white : .primary)
                                        .padding(.horizontal, 13)
                                        .padding(.vertical, 6)
                                }
                                .buttonStyle(.plain)
                                .eraSurface(.liquidGlass, in: Capsule(), tint: selected ? accent.opacity(0.84) : nil, interactive: true)
                            }
                            Spacer()
                            Button {
                                app.activeSheet = .settings
                            } label: {
                                Image(systemName: "gearshape.fill")
                                    .padding(7)
                            }
                            .buttonStyle(.plain)
                            .eraSurface(.liquidGlass, in: Circle(), interactive: true)
                        }
                    }
                } else {
                    HStack(spacing: 8) {
                        Picker("Filter", selection: $app.filter) {
                            ForEach(MessageFilter.allCases) { item in
                                Text(item.rawValue).tag(item)
                            }
                        }
                        .pickerStyle(.segmented)

                        Button {
                            app.activeSheet = .settings
                        } label: {
                            Image(systemName: "gearshape")
                        }
                        .buttonStyle(.bordered)
                    }
                }
            }
            .padding(.horizontal, 14)
            .padding(.top, 12)
            .padding(.bottom, 10)

            Divider().opacity(era == .liquidGlass ? 0.35 : 0.8)

            if app.destination == .localDrafts {
                localDraftsListContent
            } else if app.filteredMessages.isEmpty {
                ScrollView {
                    emptyInboxCard
                        .padding(20)
                }
            } else {
                ScrollView {
                    LazyVStack(spacing: era == .liquidGlass ? 8 : 2) {
                        ForEach(app.filteredMessages) { msg in
                            Button {
                                app.selectMessage(msg)
                            } label: {
                                MessageRowCard(
                                    message: msg,
                                    era: era,
                                    accent: accent,
                                    isSelected: app.selectedMessage?.id == msg.id
                                )
                            }
                            .buttonStyle(.plain)
                        }
                    }
                    .padding(era == .liquidGlass ? 12 : 8)
                }
            }
        }
        .searchable(text: $app.searchText, prompt: "Search messages")
    }

    private var localDraftsListContent: some View {
        ScrollView {
            LazyVStack(spacing: 10) {
                if app.localDrafts.isEmpty {
                    VStack(spacing: 12) {
                        Image(systemName: "doc.text")
                            .font(.system(size: 36))
                            .foregroundStyle(.secondary)
                        Text("No Offline Drafts")
                            .font(.headline)
                        Text("Drafts saved in Compose are stored locally in SQLite so you can keep writing offline.")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .multilineTextAlignment(.center)
                    }
                    .padding(32)
                } else {
                    ForEach(app.localDrafts) { draft in
                        HStack(alignment: .top, spacing: 12) {
                            VStack(alignment: .leading, spacing: 4) {
                                HStack {
                                    Text(draft.subject.isEmpty ? "(No Subject)" : draft.subject)
                                        .font(.headline)
                                    Spacer()
                                    Text(draft.format.label)
                                        .font(.caption2.weight(.semibold))
                                        .padding(.horizontal, 7)
                                        .padding(.vertical, 2)
                                        .background(accent.opacity(0.15), in: Capsule())
                                        .foregroundStyle(accent)
                                }
                                Text(draft.to.isEmpty ? "No recipient" : "To: \(draft.to)")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                Text(draft.body.replacingOccurrences(of: "\n", with: " "))
                                    .font(.subheadline)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(2)
                            }
                            Button(role: .destructive) {
                                app.deleteDraft(draft)
                            } label: {
                                Image(systemName: "trash")
                                    .foregroundStyle(.red)
                            }
                            .buttonStyle(.plain)
                        }
                        .padding(14)
                        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).rowCornerRadius, style: .continuous), interactive: true, classicMaterial: .regularMaterial)
                        .onTapGesture {
                            let full = (try? app.core?.getLocalDraft(id: draft.id)) ?? draft
                            app.activeSheet = .compose(draft: full, replyTo: nil)
                        }
                    }
                }
            }
            .padding(16)
            .padding(.bottom, 84)
        }
    }

    // MARK: - Detail Column

    @ViewBuilder
    private var detailColumn: some View {
        if let summary = app.selectedMessage {
            MessageDetailView(summary: summary)
        } else {
            VStack(spacing: 16) {
                EraAppIconBadge(era: era, size: 72)
                Text("Select a Message")
                    .font(.title3.weight(.semibold))
                Text("Zero-WebView CoreGraphics HTML rendering powered by burnmail_core.")
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                HStack(spacing: 10) {
                    Button {
                        app.activeSheet = .compose(draft: nil, replyTo: nil)
                    } label: {
                        Label("New Mail", systemImage: "square.and.pencil")
                    }
                    .eraProminentButton(era, accent: accent)

                    Button {
                        app.activeSheet = .settings
                    } label: {
                        Label("Switch Era", systemImage: "sparkles")
                    }
                    .eraSecondaryButton(era)
                }
            }
            .padding(32)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }

    // MARK: - Shared Helpers

    private var emptyInboxCard: some View {
        VStack(spacing: 14) {
            EraAppIconBadge(era: era, size: 60)
            Text(app.accounts.isEmpty ? "No Account Connected" : "All Caught Up")
                .font(.headline)
            Text(app.accounts.isEmpty
                 ? "Sign in with Outlook OAuth 2.0, add an IMAP/SMTP account, or scan a burnmail:// pairing QR from another device."
                 : "No messages match the current filter.")
                .font(.subheadline)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
            VStack(spacing: 10) {
                if app.accounts.isEmpty {
                    Button {
                        app.activeSheet = .addAccount
                    } label: {
                        Label("Add Account", systemImage: "plus")
                            .lineLimit(1)
                            .frame(maxWidth: .infinity)
                    }
                    .eraProminentButton(era, accent: accent)

                    Button {
                        app.activeSheet = .configSyncImport(initialUri: nil)
                    } label: {
                        Label("Import QR", systemImage: "qrcode")
                            .lineLimit(1)
                            .frame(maxWidth: .infinity)
                    }
                    .eraSecondaryButton(era)
                }
            }
            .frame(maxWidth: 220)
        }
        .padding(24)
        .frame(maxWidth: .infinity)
        .eraSurface(era, in: RoundedRectangle(cornerRadius: EraMetrics(era: era).cardRadius, style: .continuous), classicMaterial: .regularMaterial)
    }

    private var eraBadgeTag: some View {
        Text(era == .liquidGlass ? "Liquid Glass" : "Classic 18")
            .font(.caption2.weight(.semibold))
            .padding(.horizontal, 8)
            .padding(.vertical, 3)
            .foregroundStyle(accent)
            .background(accent.opacity(0.14), in: Capsule())
    }

    private var currentDestinationTitle: String {
        switch app.destination {
        case .allInboxes: return "All Inboxes"
        case .localDrafts: return "Local Drafts"
        case .folder(_, _, let title): return title
        }
    }

    private var subtitleSummary: String {
        let unread = app.messages.filter { !$0.isRead }.count
        return "\(app.messages.count) msgs • \(unread) unread"
    }

    private func toastPill(text: String, isError: Bool) -> some View {
        HStack(spacing: 8) {
            Image(systemName: isError ? "exclamationmark.triangle.fill" : "checkmark.circle.fill")
                .foregroundStyle(isError ? .red : accent)
            Text(text)
                .font(.subheadline.weight(.medium))
                .lineLimit(2)
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 10)
        .eraSurface(era, in: Capsule(), tint: isError ? Color.red.opacity(0.18) : nil, interactive: false, classicMaterial: .regularMaterial)
        .shadow(color: .black.opacity(0.12), radius: 10, y: 4)
        .onTapGesture {
            app.errorBanner = nil
            app.statusBanner = nil
        }
    }

    @ViewBuilder
    private func sheetView(for sheet: ActiveSheet) -> some View {
        switch sheet {
        case .compose(let draft, let replyTo):
            ComposeView(initialDraft: draft, replyTo: replyTo)
        case .settings:
            SettingsAndSyncView()
        case .addAccount:
            AddAccountSheetView()
        case .configSyncExport:
            ConfigSyncExportView()
        case .configSyncImport(let uri):
            ConfigSyncImportView(initialUri: uri)
        }
    }
}

// MARK: - Message Row Card (Distinct per Era)

struct MessageRowCard: View {
    let message: MailMessageSummary
    let era: AppleDesignEra
    let accent: Color
    let isSelected: Bool

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            // Unread dot + Sender monogram avatar
            ZStack(alignment: .topLeading) {
                Circle()
                    .fill(avatarGradient)
                    .frame(width: EraMetrics(era: era).avatarSize, height: EraMetrics(era: era).avatarSize)
                    .overlay(
                        Text(avatarInitials)
                            .font(.system(size: 14, weight: .semibold, design: .rounded))
                            .foregroundStyle(.white)
                    )
                    .overlay(
                        Circle()
                            .strokeBorder(Color.white.opacity(era == .liquidGlass ? 0.38 : 0.15), lineWidth: 1)
                    )

                if !message.isRead {
                    Circle()
                        .fill(accent)
                        .frame(width: 10, height: 10)
                        .overlay(Circle().stroke(Color.white, lineWidth: 1.5))
                        .offset(x: -2, y: -1)
                }
            }

            VStack(alignment: .leading, spacing: 3) {
                HStack(alignment: .firstTextBaseline) {
                    Text(message.from.shortName)
                        .font(.subheadline.weight(message.isRead ? .medium : .bold))
                        .foregroundStyle(isSelected && era == .classic18Sonoma ? .white : .primary)
                        .lineLimit(1)

                    Spacer(minLength: 6)

                    HStack(spacing: 4) {
                        if message.hasAttachments {
                            Image(systemName: "paperclip")
                                .font(.caption2)
                        }
                        if message.isFlagged {
                            Image(systemName: "flag.fill")
                                .font(.caption2)
                                .foregroundStyle(.orange)
                        }
                        Text(message.formattedShortDate)
                            .font(.caption)
                    }
                    .foregroundStyle(isSelected && era == .classic18Sonoma ? .white.opacity(0.85) : .secondary)
                }

                Text(message.subject.isEmpty ? "(No Subject)" : message.subject)
                    .font(.subheadline.weight(message.isRead ? .regular : .semibold))
                    .foregroundStyle(isSelected && era == .classic18Sonoma ? .white : .primary)
                    .lineLimit(1)

                Text(message.snippet)
                    .font(.caption)
                    .foregroundStyle(isSelected && era == .classic18Sonoma ? .white.opacity(0.85) : .secondary)
                    .lineLimit(2)
            }
        }
        .padding(.horizontal, era == .liquidGlass ? 14 : 12)
        .padding(.vertical, era == .liquidGlass ? 12 : 10)
        .frame(maxWidth: .infinity, alignment: .leading)
        .modifier(RowEraContainerModifier(era: era, isSelected: isSelected, accent: accent))
    }

    private var avatarInitials: String {
        let base = message.from.shortName.trimmingCharacters(in: .whitespacesAndNewlines)
        let parts = base.split(separator: " ")
        if parts.count >= 2 {
            return String(parts[0].prefix(1) + parts[1].prefix(1)).uppercased()
        }
        return String(base.prefix(2)).uppercased()
    }

    private var avatarGradient: LinearGradient {
        let hash = abs(message.from.email.hashValue)
        let palettes: [(Color, Color)] = [
            (Color(red: 0.96, green: 0.36, blue: 0.17), Color(red: 0.99, green: 0.56, blue: 0.24)),
            (Color(red: 0.05, green: 0.52, blue: 0.98), Color(red: 0.24, green: 0.72, blue: 1.0)),
            (Color(red: 0.44, green: 0.33, blue: 0.92), Color(red: 0.64, green: 0.48, blue: 0.98)),
            (Color(red: 0.13, green: 0.71, blue: 0.62), Color(red: 0.25, green: 0.84, blue: 0.72)),
            (Color(red: 0.92, green: 0.25, blue: 0.46), Color(red: 0.99, green: 0.46, blue: 0.58))
        ]
        let pair = palettes[hash % palettes.count]
        return LinearGradient(colors: [pair.0, pair.1], startPoint: .topLeading, endPoint: .bottomTrailing)
    }
}

private struct HeaderButtonEraModifier: ViewModifier {
    let era: AppleDesignEra

    func body(content: Content) -> some View {
        if era == .liquidGlass {
            content.eraSurface(.liquidGlass, in: Circle(), interactive: true)
        } else {
            content
        }
    }
}

private struct RowEraContainerModifier: ViewModifier {
    let era: AppleDesignEra
    let isSelected: Bool
    let accent: Color
    @Environment(\.colorScheme) private var colorScheme

    func body(content: Content) -> some View {
        switch era {
        case .liquidGlass:
            // Per Apple HIG: keep scrolling content layer crisp translucent cards so
            // floating Liquid Glass navigation/filter/dock bars refract above it cleanly.
            content
                .background(
                    RoundedRectangle(cornerRadius: 20, style: .continuous)
                        .fill(
                            isSelected
                                ? accent.opacity(colorScheme == .dark ? 0.24 : 0.14)
                                : (colorScheme == .dark ? Color.white.opacity(0.075) : Color.white.opacity(0.84))
                        )
                )
                .overlay(
                    RoundedRectangle(cornerRadius: 20, style: .continuous)
                        .strokeBorder(
                            isSelected
                                ? accent.opacity(0.55)
                                : Color.primary.opacity(colorScheme == .dark ? 0.12 : 0.06),
                            lineWidth: isSelected ? 1.2 : 0.6
                        )
                )
                .shadow(color: Color.black.opacity(colorScheme == .dark ? 0.22 : 0.045), radius: 8, y: 2)
        case .classic18Sonoma:
            content
                .background(
                    isSelected ? accent : Color.clear,
                    in: RoundedRectangle(cornerRadius: 10, style: .continuous)
                )
        }
    }
}
