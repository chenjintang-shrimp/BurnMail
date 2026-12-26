package top.lincube.burnmail.core

import androidx.compose.material3.ColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.ImageBitmap
import kotlinx.coroutines.CoroutineDispatcher

expect object PlatformServices {
    val platformName: String
    val supportsDynamicColor: Boolean
    val supportsKeepAliveService: Boolean
    val supportsBatteryOptimizationWhitelist: Boolean
    val ioDispatcher: CoroutineDispatcher

    fun defaultDbPath(): String
    fun formatEpochShort(epochMs: Long): String
    fun formatEpochFull(epochMs: Long): String
    fun loadAccounts(): List<SavedAccount>
    fun saveAccounts(accounts: List<SavedAccount>)
    fun loadSettings(): BurnMailSettings
    fun saveSettings(settings: BurnMailSettings)
    fun openBrowserUrl(url: String): Boolean
    suspend fun pickFilesToAttach(): List<DraftAttachment>
    suspend fun saveAttachmentBytes(suggestedFilename: String, bytes: ByteArray): Result<String>
    fun decodeImageBitmap(bytes: ByteArray): ImageBitmap?
    fun createBridge(): BurnMailBridge

    fun showNotification(title: String, body: String)
    fun setKeepAliveRunning(enabled: Boolean, statusDetail: String)
    fun isBatteryOptimizationIgnored(): Boolean
    fun requestIgnoreBatteryOptimizations(): Boolean
    fun registerExternalSyncHandler(handler: (() -> Unit)?)
    fun shareText(title: String, text: String): Boolean
    fun openSystemQrScanner(): Boolean
}

@Composable
expect fun platformDynamicColorScheme(darkTheme: Boolean): ColorScheme?
