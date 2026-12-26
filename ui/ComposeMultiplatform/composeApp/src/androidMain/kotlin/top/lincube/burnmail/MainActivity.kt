package top.lincube.burnmail

import android.content.Intent
import android.net.Uri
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

    private fun parseStyleIntent(intent: Intent?) {
        val raw = intent?.getStringExtra("style")?.lowercase() ?: return
        styleOverride = when (raw) {
            "md2", "m2" -> MaterialDesignStyle.M2Classic
            "md3", "m3" -> MaterialDesignStyle.M3Baseline
            "md3e", "m3e", "expressive" -> MaterialDesignStyle.M3Expressive
            else -> styleOverride
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        parseStyleIntent(intent)

        AndroidPlatformHost.init(this)
        AndroidPlatformHost.launchOpenDocuments = { cb ->
            pendingOpenCallback = cb
            openDocsLauncher.launch(arrayOf("*/*"))
        }
        AndroidPlatformHost.launchCreateDocument = { name, cb ->
            pendingSaveCallback = cb
            createDocLauncher.launch(name)
        }

        setContent {
            BurnMailApp(initialStyleOverride = styleOverride)
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        parseStyleIntent(intent)
    }

    override fun onDestroy() {
        AndroidPlatformHost.launchOpenDocuments = null
        AndroidPlatformHost.launchCreateDocument = null
        super.onDestroy()
    }
}
