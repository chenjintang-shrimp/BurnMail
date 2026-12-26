package top.lincube.burnmail

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.window.ComposeUIViewController
import top.lincube.burnmail.ui.BurnMailApp

object IosDeepLinkBridge {
    internal var pendingUri by mutableStateOf<String?>(null)

    fun handleIncomingUrl(url: String) {
        if (url.startsWith("burnmail://", ignoreCase = true)) {
            pendingUri = url
        }
    }
}

fun MainViewController() = ComposeUIViewController {
    BurnMailApp(
        incomingDeepLinkUri = IosDeepLinkBridge.pendingUri,
        onDeepLinkConsumed = { IosDeepLinkBridge.pendingUri = null }
    )
}
