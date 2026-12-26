import SwiftUI
import ComposeApp

@main
struct BurnMailiOSApp: App {
    var body: some Scene {
        WindowGroup {
            ContentView()
                .onOpenURL { url in
                    IosDeepLinkBridge.shared.handleIncomingUrl(url: url.absoluteString)
                }
        }
    }
}
