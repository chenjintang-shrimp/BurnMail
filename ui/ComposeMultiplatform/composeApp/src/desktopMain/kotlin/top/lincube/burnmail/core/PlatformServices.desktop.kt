package top.lincube.burnmail.core

import androidx.compose.material3.ColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.toComposeImageBitmap
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import org.jetbrains.skia.Image
import java.awt.BasicStroke
import java.awt.Color as AwtColor
import java.awt.Desktop
import java.awt.FileDialog
import java.awt.Frame
import java.awt.GradientPaint
import java.awt.MenuItem
import java.awt.PopupMenu
import java.awt.RenderingHints
import java.awt.SystemTray
import java.awt.TrayIcon
import java.awt.image.BufferedImage
import java.io.File
import java.net.URI
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

object DesktopTrayController {
    @Volatile
    private var trayIcon: TrayIcon? = null
    @Volatile
    private var onRestore: (() -> Unit)? = null
    @Volatile
    private var onSync: (() -> Unit)? = null
    @Volatile
    private var onQuit: (() -> Unit)? = null
    @Volatile
    private var shownHideHint = false

    val isActive: Boolean
        get() = trayIcon != null

    fun setSyncHandler(handler: (() -> Unit)?) {
        onSync = handler
    }

    fun install(onRestoreWindow: () -> Unit, onQuitApp: () -> Unit): Boolean {
        onRestore = onRestoreWindow
        onQuit = onQuitApp
        if (trayIcon != null) return true
        if (!runCatching { SystemTray.isSupported() }.getOrDefault(false)) return false

        return runCatching {
            val tray = SystemTray.getSystemTray()
            val menu = PopupMenu("BurnMail").apply {
                add(MenuItem("Open BurnMail").apply {
                    addActionListener { onRestore?.invoke() }
                })
                add(MenuItem("Sync Now").apply {
                    addActionListener { onSync?.invoke() }
                })
                addSeparator()
                add(MenuItem("Quit BurnMail").apply {
                    addActionListener { onQuit?.invoke() }
                })
            }
            val icon = TrayIcon(renderTrayIconImage(), "BurnMail — IMAP IDLE Active", menu).apply {
                isImageAutoSize = true
                addActionListener { onRestore?.invoke() }
            }
            tray.add(icon)
            trayIcon = icon
            true
        }.getOrDefault(false)
    }

    fun notifyHiddenOnce() {
        if (!shownHideHint) {
            shownHideHint = true
            showNotification(
                "BurnMail is running in the background",
                "IMAP IDLE stays connected for instant mail. Click the tray icon to reopen."
            )
        }
    }

    fun showNotification(title: String, body: String) {
        val icon = trayIcon ?: return
        runCatching {
            icon.displayMessage(title, body, TrayIcon.MessageType.INFO)
        }
    }

    fun updateTooltip(detail: String) {
        val icon = trayIcon ?: return
        runCatching {
            icon.toolTip = if (detail.isBlank()) "BurnMail" else "BurnMail — $detail"
        }
    }

    fun uninstall() {
        val icon = trayIcon ?: return
        trayIcon = null
        runCatching {
            SystemTray.getSystemTray().remove(icon)
        }
    }

    private fun renderTrayIconImage(): BufferedImage {
        val img = BufferedImage(32, 32, BufferedImage.TYPE_INT_ARGB)
        val g = img.createGraphics()
        try {
            g.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON)
            g.paint = GradientPaint(0f, 0f, AwtColor(0x00, 0x89, 0x7B), 32f, 32f, AwtColor(0x00, 0x4D, 0x40))
            g.fillRoundRect(2, 2, 28, 28, 10, 10)
            g.color = AwtColor.WHITE
            g.stroke = BasicStroke(2.2f, BasicStroke.CAP_ROUND, BasicStroke.JOIN_ROUND)
            g.drawRoundRect(7, 10, 18, 13, 3, 3)
            g.drawPolyline(intArrayOf(8, 16, 24), intArrayOf(11, 17, 11), 3)
            g.color = AwtColor(0xFF, 0x8F, 0x00)
            g.fillOval(21, 5, 6, 6)
        } finally {
            g.dispose()
        }
        return img
    }
}

actual object PlatformServices {
    private val json = Json {
        prettyPrint = true
        ignoreUnknownKeys = true
        coerceInputValues = true
    }

    private val nativeLoaded: Boolean by lazy { loadDesktopNativeLibs() }

    actual val platformName: String =
        "Desktop (${System.getProperty("os.name") ?: "JVM"})"

    actual val supportsDynamicColor: Boolean = false
    actual val supportsKeepAliveService: Boolean = runCatching { SystemTray.isSupported() }.getOrDefault(false)
    actual val supportsBatteryOptimizationWhitelist: Boolean = false
    actual val ioDispatcher: CoroutineDispatcher = Dispatchers.IO

    private fun configDir(): File {
        val os = (System.getProperty("os.name") ?: "").lowercase()
        val dir = if (os.contains("win")) {
            val appData = System.getenv("APPDATA")
            if (!appData.isNullOrBlank()) File(appData, "BurnMail")
            else File(System.getProperty("user.home"), ".burnmail")
        } else {
            val xdg = System.getenv("XDG_CONFIG_HOME")
            if (!xdg.isNullOrBlank()) File(xdg, "burnmail")
            else File(System.getProperty("user.home"), ".config/burnmail")
        }
        dir.mkdirs()
        return dir
    }

    actual fun defaultDbPath(): String = File(configDir(), "burnmail_cmp.db").absolutePath

    actual fun formatEpochShort(epochMs: Long): String {
        if (epochMs <= 0L) return ""
        val now = Date()
        val dt = Date(epochMs)
        val sameDay = SimpleDateFormat("yyyyMMdd", Locale.US).format(now) ==
            SimpleDateFormat("yyyyMMdd", Locale.US).format(dt)
        return if (sameDay) {
            SimpleDateFormat("HH:mm", Locale.US).format(dt)
        } else {
            SimpleDateFormat("MM/dd HH:mm", Locale.US).format(dt)
        }
    }

    actual fun formatEpochFull(epochMs: Long): String {
        if (epochMs <= 0L) return ""
        return SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.US).format(Date(epochMs))
    }

    actual fun loadAccounts(): List<SavedAccount> {
        val f = File(configDir(), "cmp_accounts.json")
        if (!f.isFile) return emptyList()
        return runCatching { json.decodeFromString<List<SavedAccount>>(f.readText()) }.getOrDefault(emptyList())
    }

    actual fun saveAccounts(accounts: List<SavedAccount>) {
        val f = File(configDir(), "cmp_accounts.json")
        runCatching { f.writeText(json.encodeToString(accounts)) }
    }

    actual fun loadSettings(): BurnMailSettings {
        val f = File(configDir(), "cmp_settings.json")
        if (!f.isFile) return BurnMailSettings()
        return runCatching { json.decodeFromString<BurnMailSettings>(f.readText()) }.getOrDefault(BurnMailSettings())
    }

    actual fun saveSettings(settings: BurnMailSettings) {
        val f = File(configDir(), "cmp_settings.json")
        runCatching { f.writeText(json.encodeToString(settings)) }
    }

    actual fun openBrowserUrl(url: String): Boolean {
        return runCatching {
            if (Desktop.isDesktopSupported() && Desktop.getDesktop().isSupported(Desktop.Action.BROWSE)) {
                Desktop.getDesktop().browse(URI(url))
                true
            } else {
                val os = (System.getProperty("os.name") ?: "").lowercase()
                val cmd = when {
                    os.contains("win") -> listOf("cmd", "/c", "start", "", url)
                    os.contains("mac") -> listOf("open", url)
                    else -> listOf("xdg-open", url)
                }
                ProcessBuilder(cmd).start()
                true
            }
        }.getOrDefault(false)
    }

    actual suspend fun pickFilesToAttach(): List<DraftAttachment> = withContext(Dispatchers.IO) {
        val os = (System.getProperty("os.name") ?: "").lowercase()
        val selected: List<File> = if (os.contains("win") && nativeLoaded) {
            runCatching {
                BurnMailJni.nativePickFiles("Attach Files").map { File(it) }
            }.getOrDefault(emptyList())
        } else {
            val dialog = FileDialog(null as Frame?, "Attach Files", FileDialog.LOAD).apply {
                isMultipleMode = true
                isVisible = true
            }
            val list = dialog.files?.toList().orEmpty()
            dialog.dispose()
            list
        }
        val maxBytes = 25L * 1024L * 1024L
        selected.mapNotNull { file ->
            if (!file.isFile || file.length() > maxBytes) return@mapNotNull null
            runCatching {
                val bytes = file.readBytes()
                DraftAttachment(file.name, guessMimeType(file.name), bytes)
            }.getOrNull()
        }
    }

    actual suspend fun saveAttachmentBytes(suggestedFilename: String, bytes: ByteArray): Result<String> =
        withContext(Dispatchers.IO) {
            val safe = sanitizeFilename(suggestedFilename)
            val os = (System.getProperty("os.name") ?: "").lowercase()
            val out: File? = if (os.contains("win") && nativeLoaded) {
                runCatching {
                    BurnMailJni.nativeSaveFile("Save Attachment As", safe)?.takeIf { it.isNotBlank() }?.let { File(it) }
                }.getOrNull()
            } else {
                val dialog = FileDialog(null as Frame?, "Save Attachment As", FileDialog.SAVE).apply {
                    file = safe
                    isVisible = true
                }
                val dir = dialog.directory
                val name = dialog.file
                dialog.dispose()
                if (!dir.isNullOrBlank() && !name.isNullOrBlank()) File(dir, name) else null
            }
            if (out == null) {
                return@withContext Result.failure(RuntimeException("Cancelled"))
            }
            runCatching {
                out.writeBytes(bytes)
                out.absolutePath
            }
        }

    actual fun decodeImageBitmap(bytes: ByteArray): ImageBitmap? {
        if (bytes.isEmpty()) return null
        return runCatching { Image.makeFromEncoded(bytes).toComposeImageBitmap() }.getOrNull()
    }

    actual fun createBridge(): BurnMailBridge = JniBurnMailBridge(nativeLoaded)

    actual fun showNotification(title: String, body: String) {
        DesktopTrayController.showNotification(title, body)
    }

    actual fun setKeepAliveRunning(enabled: Boolean, statusDetail: String) {
        DesktopTrayController.updateTooltip(
            if (enabled) statusDetail.ifBlank { "IMAP IDLE Active" } else "Background keep-alive paused"
        )
    }

    actual fun isBatteryOptimizationIgnored(): Boolean = true

    actual fun requestIgnoreBatteryOptimizations(): Boolean = false

    actual fun registerExternalSyncHandler(handler: (() -> Unit)?) {
        DesktopTrayController.setSyncHandler(handler)
    }

    actual fun shareText(title: String, text: String): Boolean {
        return runCatching {
            val sel = java.awt.datatransfer.StringSelection(text)
            java.awt.Toolkit.getDefaultToolkit().systemClipboard.setContents(sel, null)
            true
        }.getOrDefault(false)
    }

    actual fun openSystemQrScanner(): Boolean = false

    private fun loadDesktopNativeLibs(): Boolean {
        val os = (System.getProperty("os.name") ?: "").lowercase()
        val arch = (System.getProperty("os.arch") ?: "").lowercase()
        val isWin = os.contains("win")
        val isMac = os.contains("mac")
        val coreName = when {
            isWin -> "burnmail_core.dll"
            isMac -> "libburnmail_core.dylib"
            else -> "libburnmail_core.so"
        }
        val jniName = when {
            isWin -> "burnmail_jni.dll"
            isMac -> "libburnmail_jni.dylib"
            else -> "libburnmail_jni.so"
        }
        val platTag = when {
            isWin -> "windows-x64"
            isMac -> if (arch.contains("aarch64") || arch.contains("arm")) "macos-arm64" else "macos-x86_64"
            else -> if (arch.contains("aarch64") || arch.contains("arm")) "linux-arm64" else "linux-x86_64"
        }
        val searchDirs = buildList {
            System.getProperty("compose.application.resources.dir")?.let {
                add(File(it))
                add(File(it, platTag))
            }
            System.getProperty("jpackage.app-path")?.let { appPath ->
                val appDir = File(appPath).parentFile
                if (appDir != null) {
                    add(appDir)
                    add(File(appDir, "app"))
                    add(File(appDir, "app/resources"))
                    add(File(appDir, "native-libs/$platTag"))
                    appDir.parentFile?.let { parent ->
                        add(parent)
                        add(File(parent, "lib"))
                        add(File(parent, "lib/app"))
                    }
                }
            }
            System.getProperty("burnmail.native.dir")?.let {
                add(File(it, platTag))
                add(File(it))
            }
            add(File("native-libs/$platTag"))
            add(File("composeApp/native-libs/$platTag"))
            add(File("../../../build/windows/x64/release"))
            add(File("../../build/windows/x64/release"))
            add(File("../../../build/macosx/arm64/release"))
            add(File("../../../build/linux/x86_64/release"))
        }
        for (dir in searchDirs) {
            val core = File(dir, coreName)
            val jni = File(dir, jniName)
            if (jni.isFile) {
                return runCatching {
                    if (core.isFile) System.load(core.absolutePath)
                    System.load(jni.absolutePath)
                    true
                }.getOrDefault(false)
            }
        }
        return runCatching {
            System.loadLibrary("burnmail_core")
            System.loadLibrary("burnmail_jni")
            true
        }.getOrDefault(false)
    }
}

@Composable
actual fun platformDynamicColorScheme(darkTheme: Boolean): ColorScheme? = null
