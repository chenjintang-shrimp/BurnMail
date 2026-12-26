package top.lincube.burnmail

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import top.lincube.burnmail.core.AndroidPlatformHost
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.ui.BurnMailApp

class MainActivity : ComponentActivity() {
    private var pendingOpenCallback: ((List<Uri>) -> Unit)? = null
    private var pendingSaveCallback: ((Uri?) -> Unit)? = null
    private var styleOverride by mutableStateOf<MaterialDesignStyle?>(null)
    private var pendingDeepLinkUri by mutableStateOf<String?>(null)

    private val openDocsLauncher = registerForActivityResult(
        ActivityResultContracts.OpenMultipleDocuments()
    ) { uris ->
        pendingOpenCallback?.invoke(uris)
        pendingOpenCallback = null
    }

    private val createDocLauncher = registerForActivityResult(
        ActivityResultContracts.CreateDocument("*/*")
    ) { uri ->
        pendingSaveCallback?.invoke(uri)
        pendingSaveCallback = null
    }

    private val notificationPermLauncher = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { /* Permission granted or denied; channels are already created */ }

    private fun parseIncomingIntent(intent: Intent?) {
        val rawStyle = intent?.getStringExtra("style")?.lowercase()
        if (rawStyle != null) {
            styleOverride = when (rawStyle) {
                "md2", "m2" -> MaterialDesignStyle.M2Classic
                "md3", "m3" -> MaterialDesignStyle.M3Baseline
                "md3e", "m3e", "expressive" -> MaterialDesignStyle.M3Expressive
                else -> styleOverride
            }
        }
        val uri = intent?.dataString
        if (!uri.isNullOrBlank() && uri.startsWith("burnmail://", ignoreCase = true)) {
            pendingDeepLinkUri = uri
        }
    }

    private fun ensureNotificationPermission() {
        BurnMailNotifications.ensureChannels(this)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
                notificationPermLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        parseIncomingIntent(intent)

        AndroidPlatformHost.init(this)
        ensureNotificationPermission()
        AndroidPlatformHost.launchOpenDocuments = { cb ->
            pendingOpenCallback = cb
            openDocsLauncher.launch(arrayOf("*/*"))
        }
        AndroidPlatformHost.launchCreateDocument = { name, cb ->
            pendingSaveCallback = cb
            createDocLauncher.launch(name)
        }

        setContent {
            BurnMailApp(
                initialStyleOverride = styleOverride,
                incomingDeepLinkUri = pendingDeepLinkUri,
                onDeepLinkConsumed = { pendingDeepLinkUri = null }
            )
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        parseIncomingIntent(intent)
    }

    override fun onDestroy() {
        AndroidPlatformHost.launchOpenDocuments = null
        AndroidPlatformHost.launchCreateDocument = null
        super.onDestroy()
    }
}
