@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package top.lincube.burnmail.core

import androidx.compose.material3.ColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.toComposeImageBitmap
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.usePinned
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.IO
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import org.jetbrains.skia.Image
import platform.Foundation.*
import platform.UIKit.UIApplication
import platform.UIKit.UIDevice
import platform.UserNotifications.*

actual object PlatformServices {
    private val json = Json {
        prettyPrint = true
        ignoreUnknownKeys = true
        coerceInputValues = true
    }

    actual val platformName: String =
        "${UIDevice.currentDevice.systemName} ${UIDevice.currentDevice.systemVersion}"

    actual val supportsDynamicColor: Boolean = false
    actual val supportsKeepAliveService: Boolean = false
    actual val supportsBatteryOptimizationWhitelist: Boolean = false
    actual val ioDispatcher: CoroutineDispatcher = Dispatchers.IO

    private fun docsDir(): String {
        val urls = NSFileManager.defaultManager.URLsForDirectory(NSDocumentDirectory, NSUserDomainMask)
        return (urls.firstOrNull() as? NSURL)?.path ?: NSTemporaryDirectory()
    }

    actual fun defaultDbPath(): String = "${docsDir()}/burnmail_cmp.db"

    actual fun formatEpochShort(epochMs: Long): String {
        if (epochMs <= 0L) return ""
        val date = NSDate.dateWithTimeIntervalSince1970(epochMs.toDouble() / 1000.0)
        val fmt = NSDateFormatter().apply { dateFormat = "MM/dd HH:mm" }
        return fmt.stringFromDate(date)
    }

    actual fun formatEpochFull(epochMs: Long): String {
        if (epochMs <= 0L) return ""
        val date = NSDate.dateWithTimeIntervalSince1970(epochMs.toDouble() / 1000.0)
        val fmt = NSDateFormatter().apply { dateFormat = "yyyy-MM-dd HH:mm" }
        return fmt.stringFromDate(date)
    }

    actual fun loadAccounts(): List<SavedAccount> {
        val raw = NSUserDefaults.standardUserDefaults.stringForKey("burnmail_cmp_accounts") ?: return emptyList()
        return runCatching { json.decodeFromString<List<SavedAccount>>(raw) }.getOrDefault(emptyList())
    }

    actual fun saveAccounts(accounts: List<SavedAccount>) {
        NSUserDefaults.standardUserDefaults.setObject(json.encodeToString(accounts), "burnmail_cmp_accounts")
    }

    actual fun loadSettings(): BurnMailSettings {
        val raw = NSUserDefaults.standardUserDefaults.stringForKey("burnmail_cmp_settings") ?: return BurnMailSettings()
        return runCatching { json.decodeFromString<BurnMailSettings>(raw) }.getOrDefault(BurnMailSettings())
    }

    actual fun saveSettings(settings: BurnMailSettings) {
        NSUserDefaults.standardUserDefaults.setObject(json.encodeToString(settings), "burnmail_cmp_settings")
    }

    actual fun openBrowserUrl(url: String): Boolean {
        val nsUrl = NSURL.URLWithString(url) ?: return false
        UIApplication.sharedApplication.openURL(nsUrl, emptyMap<Any?, Any>(), null)
        return true
    }

    actual suspend fun pickFilesToAttach(): List<DraftAttachment> = emptyList()

    actual suspend fun saveAttachmentBytes(suggestedFilename: String, bytes: ByteArray): Result<String> {
        val safe = sanitizeFilename(suggestedFilename)
        val path = "${docsDir()}/$safe"
        val ok = if (bytes.isEmpty()) {
            NSData().writeToFile(path, atomically = true)
        } else {
            bytes.usePinned { pinned ->
                NSData.dataWithBytes(pinned.addressOf(0), bytes.size.toULong())
                    .writeToFile(path, atomically = true)
            }
        }
        return if (ok) Result.success(path) else Result.failure(RuntimeException("Failed to write $safe"))
    }

    actual fun decodeImageBitmap(bytes: ByteArray): ImageBitmap? {
        if (bytes.isEmpty()) return null
        return runCatching { Image.makeFromEncoded(bytes).toComposeImageBitmap() }.getOrNull()
    }

    actual fun createBridge(): BurnMailBridge = IosBurnMailBridge()

    private var iosNotifRequested = false

    actual fun showNotification(title: String, body: String) {
        val center = UNUserNotificationCenter.currentNotificationCenter()
        if (!iosNotifRequested) {
            iosNotifRequested = true
            center.requestAuthorizationWithOptions(
                UNAuthorizationOptionAlert or UNAuthorizationOptionSound or UNAuthorizationOptionBadge
            ) { _, _ -> }
        }
        val content = UNMutableNotificationContent().apply {
            setTitle(title.ifBlank { "BurnMail" })
            setBody(body)
            setSound(UNNotificationSound.defaultSound())
        }
        val req = UNNotificationRequest.requestWithIdentifier(
            identifier = "burnmail-${NSDate().timeIntervalSince1970}",
            content = content,
            trigger = null
        )
        center.addNotificationRequest(req, withCompletionHandler = null)
    }

    actual fun setKeepAliveRunning(enabled: Boolean, statusDetail: String) {
        // iOS manages background fetch via BGAppRefreshTask / APNs
    }

    actual fun isBatteryOptimizationIgnored(): Boolean = true

    actual fun requestIgnoreBatteryOptimizations(): Boolean = false

    actual fun registerExternalSyncHandler(handler: (() -> Unit)?) {
        // Handled by iOS scene lifecycle
    }

    actual fun shareText(title: String, text: String): Boolean {
        return runCatching {
            platform.UIKit.UIPasteboard.generalPasteboard.string = text
            true
        }.getOrDefault(false)
    }

    actual fun openSystemQrScanner(): Boolean = false
}

@Composable
actual fun platformDynamicColorScheme(darkTheme: Boolean): ColorScheme? = null
