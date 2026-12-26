package top.lincube.burnmail.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.key.*
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.text.AnnotatedString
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
import kotlin.math.abs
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
    val clipboard = LocalClipboardManager.current
    val haptic = LocalHapticFeedback.current
    val focusRequester = remember { FocusRequester() }
    val accentColor = MaterialTheme.colorScheme.primary

    val decodedImages = remember(html) { mutableStateMapOf<String, ImageBitmap>() }
    val imageDims = remember(html) { mutableStateMapOf<String, Pair<Float, Float>>() }
    val requestedRemote = remember(html) { mutableSetOf<String>() }
    var imageVersion by remember(html) { mutableStateOf(0) }

    var selection by remember(html) { mutableStateOf(HtmlTextSelection()) }
    var selStartDoc by remember(html) { mutableStateOf(Offset.Zero) }
    var selEndDoc by remember(html) { mutableStateOf(Offset.Zero) }
    var draggingHandle by remember(html) { mutableStateOf(false) }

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
            .verticalScroll(scrollState, enabled = !draggingHandle)
    ) {
        val viewportDp = maxWidth.value.coerceAtLeast(240f)
        val viewportPx = (viewportDp - 24f).coerceAtLeast(200f)

        var paintResult by remember(html) { mutableStateOf(HtmlPaintResult()) }
        var docHandle by remember(html) { mutableStateOf(0L) }

        fun applySelection(sel: HtmlTextSelection) {
            selection = sel
            if (sel.rects.isNotEmpty()) {
                val first = sel.rects.first()
                val last = sel.rects.last()
                selStartDoc = Offset(first.x, first.y + first.h * 0.5f)
                selEndDoc = Offset(last.x + last.w, last.y + last.h * 0.5f)
            }
        }

        fun clearSelection() {
            selection = HtmlTextSelection()
        }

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
            selection = HtmlTextSelection()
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

        val contentHeightDp = (paintResult.height + 40f).coerceAtLeast(220f).dp
        val pad = with(density) { 12.dp.toPx() }
        val scale = density.density
        val highlightColor = accentColor.copy(alpha = 0.28f)

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(contentHeightDp)
                .focusRequester(focusRequester)
                .focusable()
                .onPreviewKeyEvent { ev ->
                    if (ev.type != KeyEventType.KeyDown || docHandle == 0L) return@onPreviewKeyEvent false
                    val mod = ev.isCtrlPressed || ev.isMetaPressed
                    when {
                        mod && ev.key == Key.C && selection.text.isNotEmpty() -> {
                            clipboard.setText(AnnotatedString(selection.text))
                            true
                        }
                        mod && ev.key == Key.A -> {
                            applySelection(bridge.htmlDocSelectAll(docHandle))
                            true
                        }
                        ev.key == Key.Escape && selection.text.isNotEmpty() -> {
                            clearSelection()
                            true
                        }
                        else -> false
                    }
                }
        ) {
            Canvas(
                modifier = Modifier
                    .fillMaxSize()
                    // Mouse drag-to-select (desktop) without blocking touch vertical scroll on Android
                    .pointerInput(docHandle, scale) {
                        awaitEachGesture {
                            val down = awaitFirstDown(requireUnconsumed = false)
                            if (docHandle == 0L || down.type != PointerType.Mouse) return@awaitEachGesture
                            val anchorX = (down.position.x - pad) / scale
                            val anchorY = (down.position.y - pad) / scale
                            var dragged = false
                            while (true) {
                                val event = awaitPointerEvent()
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                if (!change.pressed) break
                                val dx = change.position.x - down.position.x
                                val dy = change.position.y - down.position.y
                                if (!dragged && (abs(dx) > 4f || abs(dy) > 4f)) {
                                    dragged = true
                                    focusRequester.requestFocus()
                                }
                                if (dragged) {
                                    change.consume()
                                    val fx = (change.position.x - pad) / scale
                                    val fy = (change.position.y - pad) / scale
                                    applySelection(bridge.htmlDocSelectRange(docHandle, anchorX, anchorY, fx, fy))
                                }
                            }
                        }
                    }
                    // Tap (link or clear), double-tap (word), long-press (word + handles on mobile)
                    .pointerInput(docHandle, scale) {
                        detectTapGestures(
                            onTap = { offset ->
                                focusRequester.requestFocus()
                                if (selection.text.isNotEmpty()) {
                                    clearSelection()
                                } else if (docHandle != 0L) {
                                    val docX = (offset.x - pad) / scale
                                    val docY = (offset.y - pad) / scale
                                    val url = bridge.htmlDocHitTestLink(docHandle, docX, docY)
                                    if (!url.isNullOrBlank()) onLinkClick(url)
                                }
                            },
                            onDoubleTap = { offset ->
                                if (docHandle != 0L) {
                                    focusRequester.requestFocus()
                                    val docX = (offset.x - pad) / scale
                                    val docY = (offset.y - pad) / scale
                                    applySelection(bridge.htmlDocSelectWord(docHandle, docX, docY))
                                }
                            },
                            onLongPress = { offset ->
                                if (docHandle != 0L) {
                                    focusRequester.requestFocus()
                                    haptic.performHapticFeedback(HapticFeedbackType.LongPress)
                                    val docX = (offset.x - pad) / scale
                                    val docY = (offset.y - pad) / scale
                                    applySelection(bridge.htmlDocSelectWord(docHandle, docX, docY))
                                }
                            }
                        )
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

                // Translucent selection highlight rectangles
                if (selection.rects.isNotEmpty()) {
                    val rr = 2f * scale
                    for (sr in selection.rects) {
                        drawRoundRect(
                            color = highlightColor,
                            topLeft = Offset(pad + sr.x * scale, pad + sr.y * scale),
                            size = Size((sr.w * scale).coerceAtLeast(2f), (sr.h * scale).coerceAtLeast(2f)),
                            cornerRadius = CornerRadius(rr, rr)
                        )
                    }
                }
            }

            // Draggable selection handles + floating Material Copy / Select All action bar
            if (selection.text.isNotEmpty() && selection.rects.isNotEmpty() && docHandle != 0L) {
                val firstR = selection.rects.first()
                val lastR = selection.rects.last()
                val handleTouchPx = with(density) { 32.dp.toPx() }

                // Start teardrop handle
                Box(
                    modifier = Modifier
                        .offset {
                            IntOffset(
                                (pad + firstR.x * scale - handleTouchPx * 0.5f).roundToInt(),
                                (pad + (firstR.y + firstR.h) * scale - 4f).roundToInt()
                            )
                        }
                        .size(32.dp)
                        .pointerInput(docHandle, scale) {
                            detectDragGestures(
                                onDragStart = { draggingHandle = true },
                                onDragEnd = { draggingHandle = false },
                                onDragCancel = { draggingHandle = false },
                                onDrag = { change, dragAmount ->
                                    change.consume()
                                    val nextStart = Offset(
                                        selStartDoc.x + dragAmount.x / scale,
                                        selStartDoc.y + dragAmount.y / scale
                                    )
                                    selStartDoc = nextStart
                                    val updated = bridge.htmlDocSelectRange(
                                        docHandle,
                                        nextStart.x, nextStart.y,
                                        selEndDoc.x, selEndDoc.y
                                    )
                                    if (updated.text.isNotEmpty()) selection = updated
                                }
                            )
                        }
                ) {
                    Canvas(modifier = Modifier.fillMaxSize()) {
                        drawCircle(color = accentColor, radius = 6.dp.toPx(), center = Offset(size.width * 0.5f, 8.dp.toPx()))
                        drawLine(
                            color = accentColor,
                            start = Offset(size.width * 0.5f, 0f),
                            end = Offset(size.width * 0.5f, 6.dp.toPx()),
                            strokeWidth = 2.dp.toPx()
                        )
                    }
                }

                // End teardrop handle
                Box(
                    modifier = Modifier
                        .offset {
                            IntOffset(
                                (pad + (lastR.x + lastR.w) * scale - handleTouchPx * 0.5f).roundToInt(),
                                (pad + (lastR.y + lastR.h) * scale - 4f).roundToInt()
                            )
                        }
                        .size(32.dp)
                        .pointerInput(docHandle, scale) {
                            detectDragGestures(
                                onDragStart = { draggingHandle = true },
                                onDragEnd = { draggingHandle = false },
                                onDragCancel = { draggingHandle = false },
                                onDrag = { change, dragAmount ->
                                    change.consume()
                                    val nextEnd = Offset(
                                        selEndDoc.x + dragAmount.x / scale,
                                        selEndDoc.y + dragAmount.y / scale
                                    )
                                    selEndDoc = nextEnd
                                    val updated = bridge.htmlDocSelectRange(
                                        docHandle,
                                        selStartDoc.x, selStartDoc.y,
                                        nextEnd.x, nextEnd.y
                                    )
                                    if (updated.text.isNotEmpty()) selection = updated
                                }
                            )
                        }
                ) {
                    Canvas(modifier = Modifier.fillMaxSize()) {
                        drawCircle(color = accentColor, radius = 6.dp.toPx(), center = Offset(size.width * 0.5f, 8.dp.toPx()))
                        drawLine(
                            color = accentColor,
                            start = Offset(size.width * 0.5f, 0f),
                            end = Offset(size.width * 0.5f, 6.dp.toPx()),
                            strokeWidth = 2.dp.toPx()
                        )
                    }
                }

                // Floating action pill (Copy / Select All / Clear)
                val barY = if (firstR.y > 46f) {
                    (pad + firstR.y * scale - with(density) { 44.dp.toPx() }).roundToInt().coerceAtLeast(4)
                } else {
                    (pad + (lastR.y + lastR.h) * scale + with(density) { 18.dp.toPx() }).roundToInt()
                }
                val barX = (pad + firstR.x * scale).roundToInt()
                    .coerceIn(8, (viewportDp * scale - with(density) { 210.dp.toPx() }).roundToInt().coerceAtLeast(8))

                Surface(
                    modifier = Modifier.offset { IntOffset(barX, barY) },
                    shape = RoundedCornerShape(999.dp),
                    shadowElevation = 6.dp,
                    tonalElevation = 4.dp,
                    color = MaterialTheme.colorScheme.surfaceContainerHigh
                ) {
                    Row(
                        modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        TextButton(
                            onClick = {
                                clipboard.setText(AnnotatedString(selection.text))
                                clearSelection()
                            },
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 2.dp)
                        ) {
                            Text("Copy", style = MaterialTheme.typography.labelLarge)
                        }
                        TextButton(
                            onClick = { applySelection(bridge.htmlDocSelectAll(docHandle)) },
                            contentPadding = PaddingValues(horizontal = 10.dp, vertical = 2.dp)
                        ) {
                            Text("Select All", style = MaterialTheme.typography.labelLarge)
                        }
                        TextButton(
                            onClick = { clearSelection() },
                            contentPadding = PaddingValues(horizontal = 8.dp, vertical = 2.dp)
                        ) {
                            Text("×", style = MaterialTheme.typography.labelLarge)
                        }
                    }
                }
            }
        }
    }
}
