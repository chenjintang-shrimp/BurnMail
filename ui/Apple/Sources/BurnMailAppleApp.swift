import SwiftUI

@main
public struct BurnMailAppleApp: App {
    @StateObject private var appState = BurnMailAppState()

    public init() {}

    public var body: some Scene {
        WindowGroup {
            BurnMailRootView()
                .environmentObject(appState)
                .preferredColorScheme(appState.settings.themeMode.preferredColorScheme)
                .onOpenURL { url in
                    appState.handleIncomingUrl(url)
                }
        }
        #if os(macOS)
        .windowStyle(.automatic)
        .defaultSize(width: 1180, height: 760)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("New Message") {
                    appState.activeSheet = .compose(draft: nil, replyTo: nil)
                }
                .keyboardShortcut("n", modifiers: .command)
            }
            CommandMenu("Design Era") {
                Button("Liquid Glass (macOS Tahoe)") {
                    appState.updateSettings { $0.era = .liquidGlass }
                }
                .keyboardShortcut("1", modifiers: [.command, .shift])

                Button("Classic macOS Sonoma") {
                    appState.updateSettings { $0.era = .classic18Sonoma }
                }
                .keyboardShortcut("2", modifiers: [.command, .shift])

                Divider()

                Button("Sync / Export QR…") {
                    appState.activeSheet = .configSyncExport
                }
                .keyboardShortcut("e", modifiers: [.command, .shift])
            }
        }
        #endif
    }
}
