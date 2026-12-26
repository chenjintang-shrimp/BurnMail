package top.lincube.burnmail.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import top.lincube.burnmail.core.*
import kotlin.math.roundToInt

@Composable
fun HtmlEmailCanvas(
    bridge: BurnMailBridge,
    html: String,
    inlineAssets: Map<String, ByteArray>,
    directProxy: Boolean,
    darkSurface: Boolean,
    onLinkClick: (String) -> Unit,
    modifier: Modifier = Modifier
) {
    val density = LocalDensity.current
    val textMeasurer = rememberTextMeasurer(cacheSize = 256)
    val scope = rememberCoroutineScope()
    val scrollState = rememberScrollState()

    val decodedImages = remember(html) { mutableStateMapOf<String, ImageBitmap>() }
    val imageDims = remember(html) { mutableStateMapOf<String, Pair<Float, Float>>() }
    val requestedRemote = remember(html) { mutableSetOf<String>() }
    var imageVersion by remember(html) { mutableStateOf(0) }

    // Pre-decode inline CID assets whenever they arrive
    LaunchedEffect(html, inlineAssets) {
        withContext(Dispatchers.Default) {
            for ((cid, bytes) in inlineAssets) {
                val key = "cid:${normalizeCidKey(cid)}"
                if (decodedImages.containsKey(key)) continue
                parseImageDimensions(bytes)?.let { dims -> imageDims[key] = dims }
                PlatformServices.decodeImageBitmap(bytes)?.let { bmp ->
                    decodedImages[key] = bmp
                    imageDims[key] = bmp.width.toFloat() to bmp.height.toFloat()
                    imageVersion++
                }
            }
        }
    }

    BoxWithConstraints(
        modifier = modifier
            .background(if (darkSurface) Color(0xFF181B22) else Color.White)
            .verticalScroll(scrollState)
    ) {
        val viewportDp = maxWidth.value.coerceAtLeast(240f)
        val viewportPx = (viewportDp - 24f).coerceAtLeast(200f)

        var paintResult by remember(html) { mutableStateOf(HtmlPaintResult()) }
        var docHandle by remember(html) { mutableStateOf(0L) }

        DisposableEffect(html, viewportPx.roundToInt(), imageVersion) {
            val sizeMap = HashMap<String, Pair<Float, Float>>()
            for ((k, v) in imageDims) {
                sizeMap[k] = v
                if (k.startsWith("cid:")) {
                    sizeMap[k.removePrefix("cid:")] = v
                }
            }
            val handle = bridge.htmlDocCreate(html, null, sizeMap)
            docHandle = handle
            if (handle != 0L) {
                val res = bridge.htmlDocLayoutAndPaint(handle, viewportPx)
                paintResult = res

                // Trigger async decode / fetch for any referenced images not yet loaded
                val pending = res.commands.asSequence()
                    .filter { it.kind == DrawKinds.IMAGE && it.src.isNotBlank() }
                    .map { it.src.trim() }
                    .distinct()
                    .toList()

                for (src in pending) {
                    val normKey = if (src.startsWith("cid:", ignoreCase = true)) {
                        "cid:${normalizeCidKey(src)}"
                    } else src
                    if (decodedImages.containsKey(normKey) || requestedRemote.contains(normKey)) continue
                    requestedRemote.add(normKey)
                    scope.launch(PlatformServices.ioDispatcher) {
                        val bytes: ByteArray? = when {
                            src.startsWith("data:image/", ignoreCase = true) -> {
                                val comma = src.indexOf(',')
                                if (comma > 0) decodeBase64(src.substring(comma + 1)) else null
                            }
                            src.startsWith("cid:", ignoreCase = true) -> {
                                val cidKey = normalizeCidKey(src)
                                inlineAssets.entries.firstOrNull { normalizeCidKey(it.key) == cidKey }?.value
                            }
                            src.startsWith("http://", ignoreCase = true) || src.startsWith("https://", ignoreCase = true) -> {
                                bridge.httpFetchUrl(src, directProxy)
                            }
                            else -> null
                        }
                        if (bytes != null && bytes.isNotEmpty()) {
                            val bmp = PlatformServices.decodeImageBitmap(bytes)
                            if (bmp != null) {
                                withContext(Dispatchers.Main) {
                                    decodedImages[normKey] = bmp
                                    imageDims[normKey] = bmp.width.toFloat() to bmp.height.toFloat()
                                    imageVersion++
                                }
                            }
                        }
                    }
                }
            }
            onDispose {
                if (handle != 0L) {
                    bridge.htmlDocDestroy(handle)
                }
                if (docHandle == handle) docHandle = 0L
            }
        }

        val contentHeightDp = (paintResult.height + 32f).coerceAtLeast(220f).dp
        val pad = with(density) { 12.dp.toPx() }
        val scale = density.density

        Canvas(
            modifier = Modifier
                .fillMaxWidth()
                .height(contentHeightDp)
                .pointerInput(docHandle, scale) {
                    detectTapGestures { offset ->
                        if (docHandle != 0L) {
                            val docX = (offset.x - pad) / scale
                            val docY = (offset.y - pad) / scale
                            val url = bridge.htmlDocHitTestLink(docHandle, docX, docY)
                            if (!url.isNullOrBlank()) onLinkClick(url)
                        }
                    }
                }
        ) {
            val cmds = paintResult.commands
            for (c in cmds) {
                val x = pad + c.x * scale
                val y = pad + c.y * scale
                val w = c.w * scale
                val h = c.h * scale
                val col = Color(c.color.toInt())

                when (c.kind) {
                    DrawKinds.FILL_RECT -> {
                        if (w > 0f && h > 0f) {
                            if (c.r > 0.5f) {
                                val rr = c.r * scale
                                drawRoundRect(
                                    color = col,
                                    topLeft = Offset(x, y),
                                    size = Size(w, h),
                                    cornerRadius = CornerRadius(rr, rr)
                                )
                            } else {
                                drawRect(color = col, topLeft = Offset(x, y), size = Size(w, h))
                            }
                        }
                    }
                    DrawKinds.BORDER -> {
                        if (w > 0f && h > 0f) {
                            val strokeW = (c.sw.coerceAtLeast(1f)) * scale
                            if (c.r > 0.5f) {
                                val rr = c.r * scale
                                drawRoundRect(
                                    color = col,
                                    topLeft = Offset(x, y),
                                    size = Size(w, h),
                                    cornerRadius = CornerRadius(rr, rr),
                                    style = Stroke(width = strokeW)
                                )
                            } else {
                                drawRect(
                                    color = col,
                                    topLeft = Offset(x, y),
                                    size = Size(w, h),
                                    style = Stroke(width = strokeW)
                                )
                            }
                        }
                    }
                    DrawKinds.TEXT -> {
                        if (c.text.isNotEmpty()) {
                            val fontFam = when {
                                c.font.contains("mono", ignoreCase = true) ||
                                    c.font.contains("consolas", ignoreCase = true) ||
                                    c.font.contains("courier", ignoreCase = true) -> FontFamily.Monospace
                                c.font.contains("serif", ignoreCase = true) &&
                                    !c.font.contains("sans", ignoreCase = true) -> FontFamily.Serif
                                else -> FontFamily.SansSerif
                            }
                            val dec = when {
                                c.under && c.strike -> TextDecoration.combine(listOf(TextDecoration.Underline, TextDecoration.LineThrough))
                                c.under -> TextDecoration.Underline
                                c.strike -> TextDecoration.LineThrough
                                else -> TextDecoration.None
                            }
                            val style = TextStyle(
                                color = col,
                                fontSize = (c.fs.coerceIn(9f, 48f)).sp,
                                fontWeight = FontWeight(c.fw.coerceIn(100, 900)),
                                fontStyle = if (c.italic) FontStyle.Italic else FontStyle.Normal,
                                fontFamily = fontFam,
                                textDecoration = dec
                            )
                            val measured = textMeasurer.measure(c.text, style = style, maxLines = 1, softWrap = false)
                            drawText(measured, topLeft = Offset(x, y))
                        }
                    }
                    DrawKinds.IMAGE -> {
                        val normKey = if (c.src.startsWith("cid:", ignoreCase = true)) {
                            "cid:${normalizeCidKey(c.src)}"
                        } else c.src.trim()
                        val bmp = decodedImages[normKey]
                        if (bmp != null && w > 1f && h > 1f) {
                            drawImage(
                                image = bmp,
                                dstOffset = IntOffset(x.roundToInt(), y.roundToInt()),
                                dstSize = IntSize(w.roundToInt().coerceAtLeast(1), h.roundToInt().coerceAtLeast(1))
                            )
                        } else if (w > 4f && h > 4f) {
                            drawRoundRect(
                                color = Color(0x18808080),
                                topLeft = Offset(x, y),
                                size = Size(w, h),
                                cornerRadius = CornerRadius(4f * scale, 4f * scale)
                            )
                        }
                    }
                    DrawKinds.LIST_MARKER -> {
                        val r = (w.coerceAtLeast(4f * scale) * 0.35f).coerceIn(2f * scale, 4f * scale)
                        drawCircle(color = col, radius = r, center = Offset(x + w * 0.5f, y + h * 0.5f))
                    }
                }
            }
        }
    }
}
