package top.lincube.burnmail

import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.ImageComposeScene
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Window
import androidx.compose.ui.window.application
import androidx.compose.ui.window.rememberWindowState
import org.jetbrains.compose.resources.painterResource
import org.jetbrains.skia.EncodedImageFormat
import top.lincube.burnmail.core.BurnMailDeepLink
import top.lincube.burnmail.core.BurnMailSettings
import top.lincube.burnmail.core.BurnMailUriCodec
import top.lincube.burnmail.core.DesktopTrayController
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.core.PlatformServices
import top.lincube.burnmail.core.QrCodeEncoder
import top.lincube.burnmail.core.QrEccLevel
import top.lincube.burnmail.core.SavedAccount
import top.lincube.burnmail.core.ThemeMode
import top.lincube.burnmail.ui.BurnMailApp
import top.lincube.burnmail.ui.eraBrandDrawable
import java.io.File

fun main(args: Array<String>) {
    if (args.contains("--smoke-test")) {
        runDesktopSmokeTest()
        return
    }
    val renderArg = args.firstOrNull { it.startsWith("--render-test=") }
    if (renderArg != null) {
        val dir = File(renderArg.removePrefix("--render-test="))
        dir.mkdirs()
        runResponsiveRenderTest(dir)
        return
    }
    val styleArg = when {
        args.contains("--style=md2") -> MaterialDesignStyle.M2Classic
        args.contains("--style=md3") -> MaterialDesignStyle.M3Baseline
        args.contains("--style=md3e") -> MaterialDesignStyle.M3Expressive
        else -> null
    }
    val initialDeepLink = args.firstOrNull { it.startsWith("burnmail://", ignoreCase = true) }
    application {
        val state = rememberWindowState(width = 1280.dp, height = 820.dp)
        var activeStyle by remember {
            mutableStateOf(styleArg ?: PlatformServices.loadSettings().designStyle)
        }
        var isWindowVisible by remember { mutableStateOf(true) }
        var pendingDeepLink by remember { mutableStateOf(initialDeepLink) }

        DisposableEffect(Unit) {
            DesktopTrayController.install(
                onRestoreWindow = {
                    isWindowVisible = true
                    state.isMinimized = false
                },
                onQuitApp = {
                    DesktopTrayController.uninstall()
                    exitApplication()
                }
            )
            onDispose {
                DesktopTrayController.uninstall()
            }
        }

        Window(
            visible = isWindowVisible,
            onCloseRequest = {
                val keepAlive = PlatformServices.loadSettings().keepAliveEnabled
                if (keepAlive && DesktopTrayController.isActive) {
                    isWindowVisible = false
                    DesktopTrayController.notifyHiddenOnce()
                } else {
                    DesktopTrayController.uninstall()
                    exitApplication()
                }
            },
            state = state,
            title = "BurnMail",
            icon = painterResource(eraBrandDrawable(activeStyle))
        ) {
            BurnMailApp(
                initialStyleOverride = styleArg,
                incomingDeepLinkUri = pendingDeepLink,
                onDeepLinkConsumed = { pendingDeepLink = null },
                onDesignStyleChanged = { activeStyle = it }
            )
        }
    }
}

private fun runResponsiveRenderTest(outDir: File) {
    val cases = listOf(
        Triple("cmp_compact_md3e.png", 390 to 820, MaterialDesignStyle.M3Expressive),
        Triple("cmp_medium_md3e.png", 720 to 820, MaterialDesignStyle.M3Expressive),
        Triple("cmp_medium2_md3e.png", 860 to 820, MaterialDesignStyle.M3Expressive),
        Triple("cmp_expanded_md3e.png", 1220 to 800, MaterialDesignStyle.M3Expressive)
    )
    for ((name, dims, st) in cases) {
        val scene = ImageComposeScene(width = dims.first, height = dims.second, density = Density(1f)) {
            BurnMailApp(initialStyleOverride = st)
        }
        try {
            scene.render(0L)
            val img = scene.render(100_000_000L)
            val data = img.encodeToData(EncodedImageFormat.PNG) ?: error("PNG encode failed")
            File(outDir, name).writeBytes(data.bytes)
            println("Rendered $name (${dims.first}x${dims.second})")
        } finally {
            scene.close()
        }
    }
}

private fun runDesktopSmokeTest() {
    val bridge = PlatformServices.createBridge()
    check(bridge.isNativeAvailable()) { "Native burnmail_jni library failed to load!" }
    val ver = bridge.version()
    println("BurnMail CMP Desktop JNI loaded: core=$ver")
    check(bridge.openClient(":memory:", false)) { "Failed to open in-memory BurnMail client" }

    val md = bridge.compileCompose("# BurnMail CMP\n\nHello **Android + iOS + Desktop**!", isTypst = false, darkTheme = false)
        .getOrThrow()
    check(md.html.contains("BurnMail CMP")) { "Markdown compile missing heading" }

    val doc = bridge.htmlDocCreate(md.html, null, emptyMap())
    check(doc != 0L) { "HTML doc creation failed" }
    val painted = bridge.htmlDocLayoutAndPaint(doc, 640f)
    check(painted.ok && painted.commands.isNotEmpty() && painted.height > 10f) {
        "HTML paint produced empty draw list"
    }
    bridge.htmlDocDestroy(doc)
    bridge.closeClient()

    // Verify burnmail:// URI config export/import + pure-Kotlin QR matrix encoding
    val sampleAccounts = listOf(
        SavedAccount(
            accountId = "alice@lincube.top",
            email = "alice@lincube.top",
            displayName = "Alice",
            password = "secret-app-password",
            imapHost = "imap.lincube.top",
            smtpHost = "smtp.lincube.top",
            directProxy = true
        )
    )
    val sampleSettings = BurnMailSettings(
        themeMode = ThemeMode.Dark,
        designStyle = MaterialDesignStyle.M2Classic,
        accentIndex = 2,
        autoRefreshMinutes = 5,
        keepAliveEnabled = true
    )
    val safeUri = BurnMailUriCodec.encodeImportUri(sampleAccounts, sampleSettings, includeCredentials = false)
    val parsedSafe = BurnMailUriCodec.parseUri(safeUri).getOrThrow() as BurnMailDeepLink.ImportConfig
    check(!parsedSafe.payload.includesCredentials) { "Safe URI should not mark credentials" }
    check(parsedSafe.payload.accounts.size == 1 && parsedSafe.payload.accounts[0].password.isEmpty()) {
        "Safe URI leaked password"
    }
    check(parsedSafe.payload.settings?.autoRefreshMinutes == 5) { "Settings auto-refresh mismatch" }

    val fullUri = BurnMailUriCodec.encodeImportUri(sampleAccounts, sampleSettings, includeCredentials = true)
    val parsedFull = BurnMailUriCodec.parseUri(fullUri).getOrThrow() as BurnMailDeepLink.ImportConfig
    check(parsedFull.payload.includesCredentials && parsedFull.payload.accounts[0].password == "secret-app-password") {
        "Full URI credential round-trip failed"
    }

    val composeUri = BurnMailUriCodec.encodeComposeUri("bob@example.com", "Hello BurnMail", "Line 1\nLine 2")
    val parsedCompose = BurnMailUriCodec.parseUri(composeUri).getOrThrow() as BurnMailDeepLink.Compose
    check(parsedCompose.to == "bob@example.com" && parsedCompose.subject == "Hello BurnMail") {
        "Compose URI round-trip failed"
    }

    val qr = QrCodeEncoder.encode(fullUri, QrEccLevel.LOW).getOrThrow()
    check(qr.size == qr.version * 4 + 17 && qr.modules.size == qr.size * qr.size) { "Invalid QR matrix dimensions" }
    // Verify top-left 7x7 finder outer border & center 3x3 dark square
    check(qr.get(0, 0) && qr.get(6, 0) && qr.get(0, 6) && qr.get(3, 3) && !qr.get(1, 1) && !qr.get(7, 0)) {
        "QR finder pattern verification failed"
    }
    // Verify dark module at (8, size - 8)
    check(qr.get(8, qr.size - 8)) { "QR dark module missing" }

    // Verify native JNI LAN one-time AES-256-GCM pairing + offline PIN-encrypted multi-part QR (3KB+ payload!)
    val bigToken = "R".repeat(1050)
    val bigAccounts = (1..3).map { idx ->
        SavedAccount(
            accountId = "outlook$idx@outlook.com",
            email = "outlook$idx@outlook.com",
            provider = top.lincube.burnmail.core.ProviderKinds.OUTLOOK,
            authKind = top.lincube.burnmail.core.AuthKinds.OAUTH2_XOAUTH2,
            accessToken = "A".repeat(1800), // Must be stripped automatically!
            refreshToken = bigToken,
            imapHost = "outlook.office365.com",
            smtpHost = "smtp-mail.outlook.com"
        )
    }
    val bigJson = BurnMailUriCodec.encodePayloadJson(bigAccounts, sampleSettings, includeCredentials = true)
    check(!bigJson.contains("AAAAA")) { "Short-lived OAuth access_token should be stripped during export!" }
    check(bigJson.length > 3200) { "Expected multi-KB payload for chunk/LAN stress test" }

    // LAN pairing round-trip + burn-after-read
    val lanSess = bridge.transferLanStart(bigJson, 60).getOrThrow()
    check(lanSess.pairUri.startsWith("burnmail://pair?v=2&") && lanSess.pairUri.length < 200) {
        "LAN pairing URI too long: ${lanSess.pairUri.length}"
    }
    val lanQr = QrCodeEncoder.encode(lanSess.pairUri, QrEccLevel.LOW).getOrThrow()
    check(lanQr.version <= 9) { "LAN pairing QR should be compact (got V${lanQr.version})" }
    val fetchedJson = bridge.transferLanFetch(lanSess.pairUri, 4000).getOrThrow()
    check(fetchedJson == bigJson) { "LAN decrypted payload mismatch!" }
    check(bridge.transferLanFetch(lanSess.pairUri, 1000).isFailure) { "Second fetch must fail after burn!" }
    bridge.transferLanStop(lanSess.handle)

    // Offline PIN-encrypted multi-part QR (out-of-order reassembly + wrong PIN rejection)
    val offlineFrames = bridge.transferOfflineEncode(bigJson, "739104", 420).getOrThrow()
    check(offlineFrames.size >= 8) { "Expected >= 8 chunks for >3KB payload" }
    check(bridge.transferOfflineDecode(offlineFrames.reversed(), "000000").isFailure) { "Wrong PIN must fail!" }
    val restoredJson = bridge.transferOfflineDecode(offlineFrames.reversed(), "739104").getOrThrow()
    check(restoredJson == bigJson) { "Offline PIN multi-part reassembly mismatch!" }
    println("BurnMail JNI LAN AES-GCM (V${lanQr.version}) & Offline PIN Multi-Part (${offlineFrames.size} frames) verified!")

    println("BurnMail URI + QR encoder verified (uriLen=${fullUri.length}, qrVersion=V${qr.version}, ${qr.size}x${qr.size})")

    println("BurnMail CMP Desktop JNI smoke test passed! (${painted.commands.size} draw commands)")
}
