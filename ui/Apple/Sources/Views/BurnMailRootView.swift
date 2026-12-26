import SwiftUI

public struct BurnMailRootView: View {
    @EnvironmentObject private var app: BurnMailAppState
    @Environment(\.horizontalSizeClass) private var horizontalSizeClass
    @State private var columnVisibility: NavigationSplitViewVisibility = .all
    @State private var selectedTab: MobileTab = .inbox
    @State private var mobilePath: [MailMessageSummary] = []

    enum MobileTab: Hashable {
        case inbox
        case mailboxes
        case drafts
        case search
    }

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
            } else if era == .liquidGlass {
                compactNativeTabLayout
            } else {
                compactClassicIOS18Layout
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
                toastBanner(text: banner, isError: app.errorBanner != nil)
                    .padding(.top, 8)
                    .transition(.move(edge: .top).combined(with: .opacity))
            }
        }
        .animation(.spring(response: 0.32, dampingFraction: 0.85), value: app.statusBanner)
        .animation(.spring(response: 0.32, dampingFraction: 0.85), value: app.errorBanner)
    }

    // MARK: - Native 3-Column Split View (macOS & iPadOS — 100% System AppKit/UIKit Chrome)

    private var splitLayout: some View {
        NavigationSplitView(columnVisibility: $columnVisibility) {
            sidebarList
                .navigationTitle("BurnMail")
                .navigationSplitViewColumnWidth(min: 170, ideal: 220, max: 280)
                #if !os(macOS)
                .toolbar(removing: era == .classic18Sonoma ? .sidebarToggle : nil)
                .toolbar {
                    if era == .classic18Sonoma {
                        ToolbarItem(placement: .topBarTrailing) {
                            Button {
                                withAnimation {
                                    columnVisibility = (columnVisibility == .all) ? .doubleColumn : .all
                                }
                            } label: {
                                Image(systemName: "sidebar.left")
                                    .foregroundStyle(accent)
                            }
                        }
                        .eraToolbarChrome(.classic18Sonoma)
                    }
                }
                #endif
        } content: {
            messageListView(showSettingsButton: true)
                .navigationTitle(currentDestinationTitle)
                .navigationSplitViewColumnWidth(min: 220, ideal: 310, max: 420)
        } detail: {
            detailPane
                .frame(minWidth: 260, maxWidth: .infinity, maxHeight: .infinity)
        }
        .navigationSplitViewStyle(.balanced)
        #if os(macOS)
        .toolbarBackground(era == .classic18Sonoma ? .visible : .automatic, for: .windowToolbar)
        .background(MacToolbarEraPatcher(era: era, accent: accent))
        #else
        .toolbarBackground(era == .classic18Sonoma ? .visible : .automatic, for: .navigationBar)
        #endif
    }

    // MARK: - Native iOS TabView + NavigationStack (100% System UIKit Liquid Glass on iOS 26/27 & Classic on iOS 18)

    #if !os(macOS)
    @ViewBuilder
    private var compactNativeTabLayout: some View {
        if #available(iOS 26.0, *) {
            TabView(selection: $selectedTab) {
                Tab("Inbox", systemImage: "tray.full.fill", value: MobileTab.inbox) {
                    inboxNavigationStack
                }
                .badge(app.messages.filter { !$0.isRead }.count)

                Tab("Mailboxes", systemImage: "folder.fill", value: MobileTab.mailboxes) {
                    NavigationStack {
                        sidebarList
                            .navigationTitle("Mailboxes")
                            .toolbar {
                                ToolbarItem(placement: .topBarTrailing) {
                                    Button {
                                        app.activeSheet = .settings
                                    } label: {
                                        Image(systemName: "gearshape")
                                    }
                                }
                            }
                    }
                }

                Tab("Drafts", systemImage: "doc.text.fill", value: MobileTab.drafts) {
                    NavigationStack {
                        localDraftsList
                            .navigationTitle("Local Drafts")
                            .toolbar {
                                ToolbarItem(placement: .topBarTrailing) {
                                    Button {
                                        app.activeSheet = .compose(draft: nil, replyTo: nil)
                                    } label: {
                                        Image(systemName: "square.and.pencil")
                                    }
                                }
                            }
                    }
                }
                .badge(app.localDrafts.count)

                Tab(value: MobileTab.search, role: .search) {
                    NavigationStack(path: $mobilePath) {
                        searchTabList
                            .navigationTitle("Search")
                            .searchable(text: $app.searchText, prompt: "Search mail, senders, subjects")
                            .navigationDestination(for: MailMessageSummary.self) { summary in
                                MessageDetailView(summary: summary)
                            }
                    }
                }
            }
            .tabBarMinimizeBehavior(.onScrollDown)
        } else {
            TabView(selection: $selectedTab) {
                inboxNavigationStack
                    .tabItem { Label("Inbox", systemImage: "tray.full.fill") }
                    .badge(app.messages.filter { !$0.isRead }.count)
                    .tag(MobileTab.inbox)

                NavigationStack {
                    sidebarList
                        .navigationTitle("Mailboxes")
                }
                .tabItem { Label("Mailboxes", systemImage: "folder.fill") }
                .tag(MobileTab.mailboxes)

                NavigationStack {
                    localDraftsList
                        .navigationTitle("Local Drafts")
                }
                .tabItem { Label("Drafts", systemImage: "doc.text.fill") }
                .badge(app.localDrafts.count)
                .tag(MobileTab.drafts)
            }
        }
    }

    private var inboxNavigationStack: some View {
        NavigationStack(path: $mobilePath) {
            messageListView(showSettingsButton: true)
                .navigationTitle(currentDestinationTitle)
                .navigationBarTitleDisplayMode(.large)
                .searchable(text: $app.searchText, prompt: "Search mail, senders, subjects")
                .navigationDestination(for: MailMessageSummary.self) { summary in
                    MessageDetailView(summary: summary)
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
    }

    private var searchTabList: some View {
        List {
            if app.filteredMessages.isEmpty {
                ContentUnavailableView.search(text: app.searchText)
            } else {
                ForEach(app.filteredMessages) { msg in
                    NavigationLink(value: msg) {
                        NativeMessageRow(message: msg, accent: accent)
                    }
                }
            }
        }
        .listStyle(.insetGrouped)
    }

    // MARK: - Classic iOS 18 Apple Mail Layout (Native NavigationStack + InsetGrouped List + Docked .bar Toolbar)

    private var compactClassicIOS18Layout: some View {
        NavigationStack(path: $mobilePath) {
            VStack(spacing: 0) {
                if app.destination != .localDrafts {
                    VStack(spacing: 8) {
                        Classic18SearchBar(text: $app.searchText, prompt: "Search", accent: accent)
                        Classic18SegmentedControl(items: MessageFilter.allCases, selection: $app.filter) { $0.rawValue }
                    }
                    .padding(.horizontal, 16)
                    .padding(.top, 4)
                    .padding(.bottom, 8)
                    .background(Color(uiColor: .systemGroupedBackground))
                }

                if app.destination == .localDrafts {
                    localDraftsList
                } else if app.filteredMessages.isEmpty {
                    emptyStateView
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .background(Color(uiColor: .systemGroupedBackground))
                } else {
                    List {
                        ForEach(app.filteredMessages) { msg in
                            NavigationLink(value: msg) {
                                NativeMessageRow(message: msg, accent: accent)
                            }
                            .swipeActions(edge: .leading) {
                                Button { app.toggleRead(msg) } label: {
                                    Label(msg.isRead ? "Unread" : "Read", systemImage: msg.isRead ? "envelope.badge" : "envelope.open")
                                }
                                .tint(.blue)
                            }
                            .swipeActions(edge: .trailing) {
                                Button { app.toggleFlag(msg) } label: {
                                    Label(msg.isFlagged ? "Unflag" : "Flag", systemImage: msg.isFlagged ? "flag.slash" : "flag.fill")
                                }
                                .tint(.orange)
                            }
                        }
                    }
                    .listStyle(.insetGrouped)
                    .refreshable {
                        app.syncAllAccounts()
                    }
                }

                // Classic iOS 18 Apple Mail docked full-width frosted bottom toolbar
                VStack(spacing: 0) {
                    Divider()
                    HStack {
                        Menu {
                            Button {
                                app.destination = .allInboxes
                                app.reloadMessages()
                            } label: {
                                Label("All Inboxes", systemImage: "tray.full")
                            }
                            Button {
                                app.destination = .localDrafts
                                app.reloadLocalDrafts()
                            } label: {
                                Label("Local Drafts (\(app.localDrafts.count))", systemImage: "doc.text")
                            }
                            Divider()
                            ForEach(app.accounts) { acc in
                                Menu(acc.email) {
                                    let folders = app.foldersByAccount[acc.id] ?? [
                                        MailFolder(accountId: acc.id, folderId: "INBOX", displayName: "Inbox", role: .inbox, totalCount: 0, unreadCount: 0)
                                    ]
                                    ForEach(folders) { f in
                                        Button(f.displayName) {
                                            app.destination = .folder(accountId: acc.id, folderId: f.folderId, title: f.displayName)
                                            app.reloadMessages()
                                        }
                                    }
                                }
                            }
                            Divider()
                            Button {
                                app.activeSheet = .configSyncExport
                            } label: {
                                Label("Export / Pair QR", systemImage: "qrcode")
                            }
                        } label: {
                            Image(systemName: "folder")
                                .font(.system(size: 19))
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
                                .font(.system(size: 20))
                                .foregroundStyle(accent)
                        }
                    }
                    .padding(.horizontal, 20)
                    .padding(.vertical, 10)
                    .background(.bar)
                }
            }
            .navigationTitle(currentDestinationTitle)
            .navigationBarTitleDisplayMode(.large)
            .toolbarBackground(.visible, for: .navigationBar)
            .toolbar {
                ToolbarItemGroup(placement: .topBarTrailing) {
                    Button {
                        app.syncAllAccounts()
                    } label: {
                        Image(systemName: "arrow.clockwise")
                    }
                    Button {
                        app.activeSheet = .settings
                    } label: {
                        Image(systemName: "gearshape")
                    }
                }
                .eraToolbarChrome(.classic18Sonoma)
            }
            .navigationDestination(for: MailMessageSummary.self) { summary in
                MessageDetailView(summary: summary)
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
    }
    #endif

    // MARK: - Native Sidebar List (macOS / iPadOS / iOS Mailboxes Tab)

    private var sidebarList: some View {
        List(selection: Binding<SidebarDestination?>(
            get: { app.destination },
            set: { newVal in
                if let v = newVal {
                    app.destination = v
                    app.reloadMessages()
                    #if !os(macOS)
                    if horizontalSizeClass == .compact {
                        selectedTab = (v == .localDrafts) ? .drafts : .inbox
                    }
                    #endif
                }
            }
        )) {
            Section("Smart Mailboxes") {
                NavigationLink(value: SidebarDestination.allInboxes) {
                    Label {
                        HStack {
                            Text("All Inboxes")
                            Spacer()
                            let unread = app.messages.filter { !$0.isRead }.count
                            if unread > 0 {
                                Text("\(unread)")
                                    .font(.caption.monospacedDigit())
                                    .foregroundStyle(.secondary)
                            }
                        }
                    } icon: {
                        Image(systemName: "tray.full.fill")
                            .foregroundStyle(accent)
                    }
                }
                .tag(SidebarDestination.allInboxes)

                NavigationLink(value: SidebarDestination.localDrafts) {
                    Label {
                        HStack {
                            Text("Local Drafts")
                            Spacer()
                            if !app.localDrafts.isEmpty {
                                Text("\(app.localDrafts.count)")
                                    .font(.caption.monospacedDigit())
                                    .foregroundStyle(.secondary)
                            }
                        }
                    } icon: {
                        Image(systemName: "doc.text.fill")
                            .foregroundStyle(.orange)
                    }
                }
                .tag(SidebarDestination.localDrafts)
            }

            ForEach(app.accounts) { account in
                Section(account.email) {
                    let folders = app.foldersByAccount[account.id] ?? [
                        MailFolder(accountId: account.id, folderId: "INBOX", displayName: "Inbox", role: .inbox, totalCount: 0, unreadCount: 0)
                    ]
                    ForEach(folders) { folder in
                        let dest = SidebarDestination.folder(accountId: account.id, folderId: folder.folderId, title: folder.displayName)
                        NavigationLink(value: dest) {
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
                                    .foregroundStyle(accent)
                            }
                        }
                        .tag(dest)
                    }
                }
            }

            Section("Quick Actions") {
                Button {
                    app.activeSheet = .configSyncExport
                } label: {
                    Label("Export / Pair QR", systemImage: "qrcode")
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)

                Button {
                    app.activeSheet = .configSyncImport(initialUri: nil)
                } label: {
                    Label("Import burnmail://", systemImage: "qrcode.viewfinder")
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)

                Button {
                    app.activeSheet = .settings
                } label: {
                    Label("Settings", systemImage: "gearshape")
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
            }
        }
        #if os(macOS)
        .listStyle(.sidebar)
        #else
        .listStyle(.insetGrouped)
        #endif
    }

    // MARK: - Native Message List (100% System UIKit/AppKit List + Toolbar + Swipe Actions)

    @ViewBuilder
    private func messageListView(showSettingsButton: Bool) -> some View {
        Group {
            if app.destination == .localDrafts {
                localDraftsList
            } else if app.filteredMessages.isEmpty {
                emptyStateView
            } else {
                #if os(macOS)
                VStack(spacing: 0) {
                    if era == .classic18Sonoma {
                        VStack(spacing: 8) {
                            Classic18SearchBar(text: $app.searchText, prompt: "Search messages", accent: accent)
                            Classic18SegmentedControl(items: MessageFilter.allCases, selection: $app.filter) { $0.rawValue }
                        }
                        .padding(.horizontal, 12)
                        .padding(.vertical, 8)
                        Divider()
                    }

                    List(app.filteredMessages, selection: Binding<MailMessageSummary?>(
                        get: { app.selectedMessage },
                        set: { newVal in
                            if let m = newVal { app.selectMessage(m) }
                        }
                    )) { msg in
                        NativeMessageRow(message: msg, accent: accent)
                            .tag(msg)
                            .swipeActions(edge: .leading) {
                                Button {
                                    app.toggleRead(msg)
                                } label: {
                                    Label(msg.isRead ? "Unread" : "Read", systemImage: msg.isRead ? "envelope.badge" : "envelope.open")
                                }
                                .tint(.blue)
                            }
                            .swipeActions(edge: .trailing) {
                                Button {
                                    app.toggleFlag(msg)
                                } label: {
                                    Label(msg.isFlagged ? "Unflag" : "Flag", systemImage: msg.isFlagged ? "flag.slash" : "flag.fill")
                                }
                                .tint(.orange)
                            }
                    }
                    .listStyle(.inset)
                }
                .modifier(OptionalNativeSearchableModifier(enabled: era == .liquidGlass, text: $app.searchText, prompt: "Search messages"))
                #else
                VStack(spacing: 0) {
                    if horizontalSizeClass == .regular && era == .classic18Sonoma {
                        VStack(spacing: 8) {
                            Classic18SearchBar(text: $app.searchText, prompt: "Search messages", accent: accent)
                            Classic18SegmentedControl(items: MessageFilter.allCases, selection: $app.filter) { $0.rawValue }
                        }
                        .padding(.horizontal, 16)
                        .padding(.vertical, 8)
                        .background(Color(uiColor: .systemGroupedBackground))
                    }

                    List {
                        ForEach(app.filteredMessages) { msg in
                            if horizontalSizeClass == .regular {
                                Button {
                                    app.selectMessage(msg)
                                } label: {
                                    NativeMessageRow(message: msg, accent: accent)
                                }
                                .buttonStyle(.plain)
                                .listRowBackground(
                                    app.selectedMessage?.id == msg.id
                                        ? (era == .classic18Sonoma ? accent.opacity(0.22) : accent.opacity(0.14))
                                        : nil
                                )
                                .swipeActions(edge: .leading) {
                                    Button { app.toggleRead(msg) } label: {
                                        Label(msg.isRead ? "Unread" : "Read", systemImage: msg.isRead ? "envelope.badge" : "envelope.open")
                                    }
                                    .tint(.blue)
                                }
                                .swipeActions(edge: .trailing) {
                                    Button { app.toggleFlag(msg) } label: {
                                        Label(msg.isFlagged ? "Unflag" : "Flag", systemImage: msg.isFlagged ? "flag.slash" : "flag.fill")
                                    }
                                    .tint(.orange)
                                }
                            } else {
                                NavigationLink(value: msg) {
                                    NativeMessageRow(message: msg, accent: accent)
                                }
                                .swipeActions(edge: .leading) {
                                    Button { app.toggleRead(msg) } label: {
                                        Label(msg.isRead ? "Unread" : "Read", systemImage: msg.isRead ? "envelope.badge" : "envelope.open")
                                    }
                                    .tint(.blue)
                                }
                                .swipeActions(edge: .trailing) {
                                    Button { app.toggleFlag(msg) } label: {
                                        Label(msg.isFlagged ? "Unflag" : "Flag", systemImage: msg.isFlagged ? "flag.slash" : "flag.fill")
                                    }
                                    .tint(.orange)
                                }
                            }
                        }
                    }
                    .listStyle(.insetGrouped)
                    .refreshable {
                        app.syncAllAccounts()
                    }
                }
                .modifier(OptionalNativeSearchableModifier(enabled: era == .liquidGlass, text: $app.searchText, prompt: "Search messages"))
                #endif
            }
        }
        .toolbar {
            #if !os(macOS)
            if horizontalSizeClass == .regular && era == .classic18Sonoma && columnVisibility != .all {
                ToolbarItem(placement: .topBarLeading) {
                    Button {
                        withAnimation {
                            columnVisibility = .all
                        }
                    } label: {
                        Image(systemName: "sidebar.left")
                            .foregroundStyle(accent)
                    }
                }
                .eraToolbarChrome(.classic18Sonoma)
            }
            #endif

            ToolbarItemGroup(placement: .primaryAction) {
                Button {
                    app.syncAllAccounts()
                } label: {
                    if app.isSyncing {
                        ProgressView()
                            .controlSize(.small)
                    } else {
                        Image(systemName: "arrow.clockwise")
                    }
                }
                .disabled(app.isSyncing)
                .help("Sync Now (⌘R)")
                .keyboardShortcut("r", modifiers: .command)

                Menu {
                    Picker("Filter", selection: $app.filter) {
                        ForEach(MessageFilter.allCases) { item in
                            Text(item.rawValue).tag(item)
                        }
                    }
                    Divider()
                    Button {
                        app.activeSheet = .configSyncExport
                    } label: {
                        Label("Export / Pair QR", systemImage: "qrcode")
                    }
                    if showSettingsButton {
                        Button {
                            app.activeSheet = .settings
                        } label: {
                            Label("Settings", systemImage: "gearshape")
                        }
                    }
                } label: {
                    Image(systemName: app.filter == .all ? "line.3.horizontal.decrease.circle" : "line.3.horizontal.decrease.circle.fill")
                }
                .help("Filter & More")

                Button {
                    app.activeSheet = .compose(draft: nil, replyTo: nil)
                } label: {
                    Image(systemName: "square.and.pencil")
                }
                .help("New Message")
            }
            .eraToolbarChrome(era)
        }
    }

    private var localDraftsList: some View {
        Group {
            if app.localDrafts.isEmpty {
                ContentUnavailableView(
                    "No Offline Drafts",
                    systemImage: "doc.text",
                    description: Text("Drafts saved in Compose are persisted locally in SQLite so you can keep editing offline.")
                )
            } else {
                List {
                    ForEach(app.localDrafts) { draft in
                        Button {
                            let full = (try? app.core?.getLocalDraft(id: draft.id)) ?? draft
                            app.activeSheet = .compose(draft: full, replyTo: nil)
                        } label: {
                            VStack(alignment: .leading, spacing: 4) {
                                HStack {
                                    Text(draft.subject.isEmpty ? "(No Subject)" : draft.subject)
                                        .font(.headline)
                                        .foregroundStyle(.primary)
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
                            .padding(.vertical, 4)
                        }
                        .swipeActions(edge: .trailing) {
                            Button(role: .destructive) {
                                app.deleteDraft(draft)
                            } label: {
                                Label("Delete", systemImage: "trash")
                            }
                        }
                    }
                }
                #if !os(macOS)
                .listStyle(.insetGrouped)
                #endif
            }
        }
    }

    // MARK: - Detail Pane

    @ViewBuilder
    private var detailPane: some View {
        if let summary = app.selectedMessage {
            MessageDetailView(summary: summary)
        } else {
            ContentUnavailableView {
                Label("No Message Selected", systemImage: "envelope.open")
            } description: {
                Text("Zero-WebView CoreGraphics HTML rendering powered by burnmail_core.")
            } actions: {
                Button {
                    app.activeSheet = .compose(draft: nil, replyTo: nil)
                } label: {
                    Label("New Message", systemImage: "square.and.pencil")
                }
                .buttonStyle(.borderedProminent)
            }
        }
    }

    private var emptyStateView: some View {
        ContentUnavailableView {
            Label(
                app.accounts.isEmpty ? "No Account Connected" : "All Caught Up",
                systemImage: app.accounts.isEmpty ? "envelope.badge.shield.half.filled" : "checkmark.circle"
            )
        } description: {
            Text(app.accounts.isEmpty
                 ? "Sign in with Outlook OAuth 2.0, add an IMAP/SMTP account, or import a burnmail:// QR from another device."
                 : "No messages match the current filter.")
        } actions: {
            if app.accounts.isEmpty {
                Button("Add Account") {
                    app.activeSheet = .addAccount
                }
                .buttonStyle(.borderedProminent)

                Button("Import QR") {
                    app.activeSheet = .configSyncImport(initialUri: nil)
                }
                .buttonStyle(.bordered)
            }
        }
    }

    private var currentDestinationTitle: String {
        switch app.destination {
        case .allInboxes: return "All Inboxes"
        case .localDrafts: return "Local Drafts"
        case .folder(_, _, let title): return title
        }
    }

    private func toastBanner(text: String, isError: Bool) -> some View {
        HStack(spacing: 8) {
            Image(systemName: isError ? "exclamationmark.triangle.fill" : "checkmark.circle.fill")
                .foregroundStyle(isError ? .red : accent)
            Text(text)
                .font(.subheadline.weight(.medium))
                .lineLimit(2)
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 10)
        .background(.regularMaterial, in: Capsule())
        .shadow(color: .black.opacity(0.14), radius: 10, y: 4)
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

// MARK: - Native Apple Mail Row Cell

struct NativeMessageRow: View {
    let message: MailMessageSummary
    let accent: Color

    var body: some View {
        HStack(alignment: .top, spacing: 11) {
            ZStack(alignment: .topLeading) {
                Circle()
                    .fill(avatarGradient)
                    .frame(width: 38, height: 38)
                    .overlay(
                        Text(avatarInitials)
                            .font(.system(size: 13, weight: .semibold, design: .rounded))
                            .foregroundStyle(.white)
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
                        .foregroundStyle(.primary)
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
                    .foregroundStyle(.secondary)
                }

                Text(message.subject.isEmpty ? "(No Subject)" : message.subject)
                    .font(.subheadline.weight(message.isRead ? .regular : .semibold))
                    .foregroundStyle(.primary)
                    .lineLimit(1)

                Text(message.snippet)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(2)
            }
        }
        .padding(.vertical, 3)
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
