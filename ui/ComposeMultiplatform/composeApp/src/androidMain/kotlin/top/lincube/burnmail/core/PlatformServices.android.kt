package top.lincube.burnmail.core

import android.content.Context
import android.content.Intent
import android.graphics.BitmapFactory
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.OpenableColumns
import android.provider.Settings
import android.system.Os
import top.lincube.burnmail.BurnMailIdleService
import top.lincube.burnmail.BurnMailNotifications
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

object AndroidPlatformHost {
    @Volatile
    lateinit var appContext: Context
        private set

    var launchOpenDocuments: (((List<Uri>) -> Unit) -> Unit)? = null
    var launchCreateDocument: ((String, (Uri?) -> Unit) -> Unit)? = null
    @Volatile
    var onSyncNowRequested: (() -> Unit)? = null

    fun init(context: Context) {
        val app = context.applicationContext
        appContext = app
        runCatching {
            val typstBin = File(app.applicationInfo.nativeLibraryDir, "libtypst_cli.so")
            if (typstBin.isFile) {
                Os.setenv("BURNMAIL_TYPST_BIN", typstBin.absolutePath, true)
            }
            Os.setenv("TMPDIR", app.cacheDir.absolutePath, true)
            Os.setenv("XDG_CACHE_HOME", app.cacheDir.absolutePath, true)
            Os.setenv("HOME", app.filesDir.absolutePath, true)
        }
    }
}

actual object PlatformServices {
    private val json = Json {
        prettyPrint = true
        ignoreUnknownKeys = true
        coerceInputValues = true
    }

    private val nativeLoaded: Boolean by lazy {
        runCatching {
            System.loadLibrary("burnmail_core")
            System.loadLibrary("burnmail_jni")
            true
        }.getOrDefault(false)
    }

    actual val platformName: String = "Android ${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT})"

    actual val supportsDynamicColor: Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
    actual val supportsKeepAliveService: Boolean = true
    actual val supportsBatteryOptimizationWhitelist: Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.M
    actual val ioDispatcher: CoroutineDispatcher = Dispatchers.IO

    private fun filesDir(): File = AndroidPlatformHost.appContext.filesDir

    actual fun defaultDbPath(): String = File(filesDir(), "burnmail_cmp.db").absolutePath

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
        val f = File(filesDir(), "cmp_accounts.json")
        if (!f.isFile) return emptyList()
        return runCatching { json.decodeFromString<List<SavedAccount>>(f.readText()) }.getOrDefault(emptyList())
    }

    actual fun saveAccounts(accounts: List<SavedAccount>) {
        val f = File(filesDir(), "cmp_accounts.json")
        runCatching { f.writeText(json.encodeToString(accounts)) }
    }

    actual fun loadSettings(): BurnMailSettings {
        val f = File(filesDir(), "cmp_settings.json")
        if (!f.isFile) return BurnMailSettings()
        return runCatching { json.decodeFromString<BurnMailSettings>(f.readText()) }.getOrDefault(BurnMailSettings())
    }

    actual fun saveSettings(settings: BurnMailSettings) {
        val f = File(filesDir(), "cmp_settings.json")
        runCatching { f.writeText(json.encodeToString(settings)) }
    }

    actual fun openBrowserUrl(url: String): Boolean {
        return runCatching {
            val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url)).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            AndroidPlatformHost.appContext.startActivity(intent)
            true
        }.getOrDefault(false)
    }

    actual suspend fun pickFilesToAttach(): List<DraftAttachment> {
        val launcher = AndroidPlatformHost.launchOpenDocuments ?: return emptyList()
        val deferred = CompletableDeferred<List<Uri>>()
        withContext(Dispatchers.Main) {
            launcher { uris -> deferred.complete(uris) }
        }
        val uris = deferred.await()
        if (uris.isEmpty()) return emptyList()
        return withContext(Dispatchers.IO) {
            val cr = AndroidPlatformHost.appContext.contentResolver
            val maxBytes = 25 * 1024 * 1024
            uris.mapNotNull { uri ->
                runCatching {
                    var displayName = "attachment.bin"
                    cr.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                        if (c.moveToFirst()) {
                            val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                            if (idx >= 0 && !c.isNull(idx)) displayName = c.getString(idx)
                        }
                    }
                    val bytes = cr.openInputStream(uri)?.use { it.readBytes() } ?: return@mapNotNull null
                    if (bytes.size > maxBytes) return@mapNotNull null
                    val mime = cr.getType(uri) ?: guessMimeType(displayName)
                    DraftAttachment(displayName, mime, bytes)
                }.getOrNull()
            }
        }
    }

    actual suspend fun saveAttachmentBytes(suggestedFilename: String, bytes: ByteArray): Result<String> {
        val safe = sanitizeFilename(suggestedFilename)
        val launcher = AndroidPlatformHost.launchCreateDocument
            ?: return Result.failure(RuntimeException("Document saver unavailable"))
        val deferred = CompletableDeferred<Uri?>()
        withContext(Dispatchers.Main) {
            launcher(safe) { uri -> deferred.complete(uri) }
        }
        val uri = deferred.await() ?: return Result.failure(RuntimeException("Cancelled"))
        return withContext(Dispatchers.IO) {
            runCatching {
                val cr = AndroidPlatformHost.appContext.contentResolver
                cr.openOutputStream(uri)?.use { it.write(bytes) }
                    ?: error("Cannot open destination URI")
                safe
            }
        }
    }

    actual fun decodeImageBitmap(bytes: ByteArray): ImageBitmap? {
        if (bytes.isEmpty()) return null
        return runCatching {
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap()
        }.getOrNull()
    }

    actual fun createBridge(): BurnMailBridge = JniBurnMailBridge(nativeLoaded)

    actual fun showNotification(title: String, body: String) {
        BurnMailNotifications.showMailNotification(AndroidPlatformHost.appContext, title, body)
    }

    actual fun setKeepAliveRunning(enabled: Boolean, statusDetail: String) {
        val ctx = AndroidPlatformHost.appContext
        if (enabled) {
            BurnMailIdleService.start(ctx, statusDetail)
        } else {
            BurnMailIdleService.stop(ctx)
        }
    }

    actual fun isBatteryOptimizationIgnored(): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return true
        val ctx = AndroidPlatformHost.appContext
        val pm = ctx.getSystemService(Context.POWER_SERVICE) as? PowerManager ?: return false
        return pm.isIgnoringBatteryOptimizations(ctx.packageName)
    }

    actual fun requestIgnoreBatteryOptimizations(): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.M) return false
        val ctx = AndroidPlatformHost.appContext
        return runCatching {
            val intent = Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS).apply {
                data = Uri.parse("package:${ctx.packageName}")
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            ctx.startActivity(intent)
            true
        }.getOrElse {
            runCatching {
                val fallback = Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS).apply {
                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                }
                ctx.startActivity(fallback)
                true
            }.getOrDefault(false)
        }
    }

    actual fun registerExternalSyncHandler(handler: (() -> Unit)?) {
        AndroidPlatformHost.onSyncNowRequested = handler
    }

    actual fun shareText(title: String, text: String): Boolean {
        val ctx = AndroidPlatformHost.appContext
        return runCatching {
            val send = Intent(Intent.ACTION_SEND).apply {
                type = "text/plain"
                putExtra(Intent.EXTRA_SUBJECT, title)
                putExtra(Intent.EXTRA_TEXT, text)
            }
            val chooser = Intent.createChooser(send, title).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            ctx.startActivity(chooser)
            true
        }.getOrDefault(false)
    }

    actual fun openSystemQrScanner(): Boolean {
        val ctx = AndroidPlatformHost.appContext
        val candidates = listOf(
            Intent("com.google.zxing.client.android.SCAN"),
            Intent(android.provider.MediaStore.INTENT_ACTION_STILL_IMAGE_CAMERA),
            Intent(android.provider.MediaStore.ACTION_IMAGE_CAPTURE)
        )
        for (intent in candidates) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            if (intent.resolveActivity(ctx.packageManager) != null) {
                if (runCatching { ctx.startActivity(intent); true }.getOrDefault(false)) {
                    return true
                }
            }
        }
        return false
    }
}

@Composable
actual fun platformDynamicColorScheme(darkTheme: Boolean): ColorScheme? {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return null
    val ctx = LocalContext.current
    return if (darkTheme) dynamicDarkColorScheme(ctx) else dynamicLightColorScheme(ctx)
}
