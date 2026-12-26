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
import top.lincube.burnmail.core.DesktopTrayController
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.core.PlatformServices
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
    application {
        val state = rememberWindowState(width = 1280.dp, height = 820.dp)
        var activeStyle by remember {
            mutableStateOf(styleArg ?: PlatformServices.loadSettings().designStyle)
        }
        var isWindowVisible by remember { mutableStateOf(true) }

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
    println("BurnMail CMP Desktop JNI smoke test passed! (${painted.commands.size} draw commands)")
}
