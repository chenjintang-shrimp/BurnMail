package top.lincube.burnmail.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.ChevronLeft
import androidx.compose.material.icons.filled.ChevronRight
import androidx.compose.material.icons.filled.ContentCopy
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.QrCode2
import androidx.compose.material.icons.filled.QrCodeScanner
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Share
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material.icons.filled.Wifi
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import top.lincube.burnmail.core.*
import top.lincube.burnmail.theme.LocalIsDarkTheme
import top.lincube.burnmail.theme.LocalMaterialDesignStyle
import top.lincube.burnmail.theme.m2DarkSurfaceColor
import kotlin.math.ceil
import kotlin.math.floor
import kotlin.random.Random

private enum class ExportTransferMode { LanEncrypted, OfflineQr }

@Composable
fun QrCodeCanvas(
    matrix: QrMatrix,
    modifier: Modifier = Modifier,
    quietZoneModules: Int = 4
) {
    Surface(
        color = Color.White,
        shape = RoundedCornerShape(16.dp),
        border = BorderStroke(1.dp, Color(0xFFDADCE0)),
        modifier = modifier
    ) {
        Canvas(
            modifier = Modifier
                .fillMaxSize()
                .padding(8.dp)
        ) {
            val totalModules = matrix.size + quietZoneModules * 2
            val minDim = minOf(size.width, size.height)
            val cellSize = minDim / totalModules.toFloat()
            val offsetX = (size.width - cellSize * totalModules) / 2f
            val offsetY = (size.height - cellSize * totalModules) / 2f

            drawRect(color = Color.White, size = size)

            for (y in 0 until matrix.size) {
                for (x in 0 until matrix.size) {
                    if (matrix.get(x, y)) {
                        val left = floor(offsetX + (x + quietZoneModules) * cellSize)
                        val top = floor(offsetY + (y + quietZoneModules) * cellSize)
                        val right = ceil(offsetX + (x + quietZoneModules + 1) * cellSize)
                        val bottom = ceil(offsetY + (y + quietZoneModules + 1) * cellSize)
                        drawRect(
                            color = Color.Black,
                            topLeft = Offset(left, top),
                            size = Size(right - left, bottom - top)
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ExportConfigQrDialog(
    state: BurnMailState,
    onDismiss: () -> Unit
) {
    val style = LocalMaterialDesignStyle.current
    val clipboard = LocalClipboardManager.current

    var mode by remember { mutableStateOf(ExportTransferMode.LanEncrypted) }
    var includeCredentials by remember { mutableStateOf(false) }

    // LAN Encrypted one-time session state
    var lanSession by remember { mutableStateOf<LanPairingSession?>(null) }
    var lanState by remember { mutableStateOf(LanTransferStates.WAITING) }
    var lanRemaining by remember { mutableStateOf(120) }
    var lanError by remember { mutableStateOf<String?>(null) }
    var lanRestartNonce by remember { mutableStateOf(0) }

    // Offline multi-part + optional PIN state
    var usePin by remember { mutableStateOf(true) }
    var pinCode by remember { mutableStateOf(Random.nextInt(100000, 999999).toString()) }
    var offlineFrames by remember { mutableStateOf<List<String>>(emptyList()) }
    var offlineError by remember { mutableStateOf<String?>(null) }
    var frameIndex by remember { mutableStateOf(0) }
    var autoCycle by remember { mutableStateOf(false) }

    val payloadJson = remember(state.accounts, state.settings, includeCredentials) {
        state.buildExportPayloadJson(includeCredentials)
    }

    // Manage LAN one-time AES-256-GCM pairing server lifecycle (burns & cleans up on exit!)
    DisposableEffect(mode, payloadJson, lanRestartNonce) {
        if (mode != ExportTransferMode.LanEncrypted) {
            lanSession = null
            onDispose {}
        } else {
            var activeHandle = 0L
            lanError = null
            lanState = LanTransferStates.WAITING
            lanRemaining = 120
            val res = state.bridge.transferLanStart(payloadJson, 120)
            res.onSuccess { sess ->
                activeHandle = sess.handle
                lanSession = sess
            }.onFailure { err ->
                lanSession = null
                lanError = err.message ?: "Could not start LAN pairing server"
            }
            onDispose {
                if (activeHandle != 0L) {
                    state.bridge.transferLanStop(activeHandle)
                }
                lanSession = null
            }
        }
    }

    // Poll LAN pairing status once per second
    LaunchedEffect(lanSession) {
        val sess = lanSession ?: return@LaunchedEffect
        while (true) {
            val st = state.bridge.transferLanStatus(sess.handle)
            lanState = st.state
            lanRemaining = st.remainingSeconds
            if (st.state != LanTransferStates.WAITING) break
            delay(500)
        }
    }

    // Encode offline frames (PBKDF2+AES-256-GCM when PIN is enabled, auto-chunked <= 420 chars)
    LaunchedEffect(mode, payloadJson, usePin, pinCode) {
        if (mode != ExportTransferMode.OfflineQr) return@LaunchedEffect
        offlineError = null
        val activePin = if (usePin && pinCode.isNotBlank()) pinCode.trim() else ""
        val encoded = withContext(PlatformServices.ioDispatcher) {
            state.bridge.transferOfflineEncode(payloadJson, activePin, 420)
        }
        encoded.onSuccess { frames ->
            offlineFrames = frames
            frameIndex = 0
        }.onFailure { err ->
            // Fallback to single v1 URI when native bridge unavailable
            if (activePin.isEmpty()) {
                offlineFrames = listOf(state.buildExportUri(includeCredentials))
                frameIndex = 0
            } else {
                offlineFrames = emptyList()
                offlineError = err.message ?: "Offline encoding failed"
            }
        }
    }

    // Optional auto-cycle for multi-part offline QR
    LaunchedEffect(mode, autoCycle, offlineFrames) {
        if (mode != ExportTransferMode.OfflineQr || !autoCycle || offlineFrames.size <= 1) return@LaunchedEffect
        while (true) {
            delay(1800)
            frameIndex = (frameIndex + 1) % offlineFrames.size
        }
    }

    val activeUri: String? = when (mode) {
        ExportTransferMode.LanEncrypted ->
            if (lanState == LanTransferStates.WAITING) lanSession?.pairUri else null
        ExportTransferMode.OfflineQr ->
            offlineFrames.getOrNull(frameIndex.coerceIn(0, (offlineFrames.size - 1).coerceAtLeast(0)))
    }
    val qrResult = remember(activeUri) {
        activeUri?.let { QrCodeEncoder.encode(it, QrEccLevel.LOW) }
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(28.dp),
        containerColor = if (style == MaterialDesignStyle.M2Classic) {
            if (LocalIsDarkTheme.current) m2DarkSurfaceColor(24.dp) else Color.White
        } else {
            MaterialTheme.colorScheme.surfaceContainerHigh
        },
        icon = { Icon(Icons.Default.QrCode2, contentDescription = null) },
        title = { Text("Export Config QR") },
        text = {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(max = 560.dp)
                    .verticalScroll(rememberScrollState())
            ) {
                // Transfer mode selector: LAN Encrypted (Default) vs Offline Multi-Part QR
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    FilterChip(
                        selected = mode == ExportTransferMode.LanEncrypted,
                        onClick = { mode = ExportTransferMode.LanEncrypted },
                        leadingIcon = { Icon(Icons.Default.Wifi, contentDescription = null, modifier = Modifier.size(16.dp)) },
                        label = { Text("LAN Encrypted", maxLines = 1, softWrap = false) }
                    )
                    FilterChip(
                        selected = mode == ExportTransferMode.OfflineQr,
                        onClick = { mode = ExportTransferMode.OfflineQr },
                        leadingIcon = { Icon(Icons.Default.Lock, contentDescription = null, modifier = Modifier.size(16.dp)) },
                        label = { Text("Offline QR", maxLines = 1, softWrap = false) }
                    )
                }

                Text(
                    if (mode == ExportTransferMode.LanEncrypted)
                        "Recommended: zero secrets inside the QR code! Transfers unlimited accounts & OAuth tokens via one-time AES-256-GCM over local Wi-Fi, then burns immediately."
                    else
                        "Cross-network / offline mode: strips short-lived access tokens, splits large configs into SHA-256 verified QR frames, with optional 6-digit PIN encryption.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )

                // Status / QR Display area
                if (mode == ExportTransferMode.LanEncrypted && lanState == LanTransferStates.DELIVERED) {
                    Surface(
                        color = MaterialTheme.colorScheme.primaryContainer,
                        shape = RoundedCornerShape(16.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Column(
                            horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.padding(18.dp)
                        ) {
                            Icon(
                                Icons.Default.CheckCircle,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.primary,
                                modifier = Modifier.size(40.dp)
                            )
                            Text(
                                "Delivered & Burned!",
                                style = MaterialTheme.typography.titleMedium,
                                fontWeight = FontWeight.Bold,
                                color = MaterialTheme.colorScheme.onPrimaryContainer
                            )
                            Text(
                                "Your encrypted config was received once and the temporary key has been wiped from memory.",
                                style = MaterialTheme.typography.bodySmall,
                                textAlign = TextAlign.Center,
                                color = MaterialTheme.colorScheme.onPrimaryContainer
                            )
                            FilledTonalButton(onClick = { lanRestartNonce++ }) {
                                Icon(Icons.Default.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(6.dp))
                                Text("New Pairing Session")
                            }
                        }
                    }
                } else if (mode == ExportTransferMode.LanEncrypted && (lanState == LanTransferStates.EXPIRED || lanError != null)) {
                    Surface(
                        color = MaterialTheme.colorScheme.errorContainer,
                        shape = RoundedCornerShape(16.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Column(
                            horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.padding(16.dp)
                        ) {
                            Text(
                                lanError ?: "One-time pairing session expired.",
                                style = MaterialTheme.typography.bodySmall,
                                textAlign = TextAlign.Center,
                                color = MaterialTheme.colorScheme.onErrorContainer
                            )
                            FilledTonalButton(onClick = { lanRestartNonce++ }) {
                                Icon(Icons.Default.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(6.dp))
                                Text("Regenerate QR")
                            }
                        }
                    }
                } else if (offlineError != null && mode == ExportTransferMode.OfflineQr) {
                    Text(offlineError!!, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                } else if (qrResult != null) {
                    qrResult.onSuccess { matrix ->
                        QrCodeCanvas(
                            matrix = matrix,
                            modifier = Modifier.size(236.dp)
                        )
                        val infoLine = if (mode == ExportTransferMode.LanEncrypted) {
                            "AES-256-GCM One-Time · ${lanRemaining}s left · QR V${matrix.version} (${matrix.size}×${matrix.size})"
                        } else {
                            val frameTag = if (offlineFrames.size > 1) "Frame ${frameIndex + 1}/${offlineFrames.size} · " else ""
                            "${frameTag}QR V${matrix.version} (${matrix.size}×${matrix.size}) · ${payloadJson.length} B"
                        }
                        Text(
                            infoLine,
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }.onFailure { err ->
                        Text(
                            err.message ?: "QR encoding failed",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error
                        )
                    }
                } else {
                    if (style == MaterialDesignStyle.M3Expressive) {
                        ExpressiveLoadingIndicator(size = 44.dp, modifier = Modifier.padding(20.dp))
                    } else {
                        CircularProgressIndicator(modifier = Modifier.padding(24.dp))
                    }
                }

                // Multi-part frame switcher (when Offline QR spans > 1 crisp frame)
                if (mode == ExportTransferMode.OfflineQr && offlineFrames.size > 1) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(6.dp)
                    ) {
                        IconButton(
                            onClick = { frameIndex = (frameIndex - 1 + offlineFrames.size) % offlineFrames.size }
                        ) {
                            Icon(Icons.Default.ChevronLeft, contentDescription = "Previous frame")
                        }
                        Text(
                            "Frame ${frameIndex + 1} / ${offlineFrames.size}",
                            style = MaterialTheme.typography.labelLarge,
                            fontWeight = FontWeight.SemiBold
                        )
                        IconButton(
                            onClick = { frameIndex = (frameIndex + 1) % offlineFrames.size }
                        ) {
                            Icon(Icons.Default.ChevronRight, contentDescription = "Next frame")
                        }
                        FilterChip(
                            selected = autoCycle,
                            onClick = { autoCycle = !autoCycle },
                            leadingIcon = {
                                Icon(
                                    if (autoCycle) Icons.Default.Pause else Icons.Default.PlayArrow,
                                    contentDescription = null,
                                    modifier = Modifier.size(16.dp)
                                )
                            },
                            label = { Text(if (autoCycle) "Pause" else "Auto", maxLines = 1, softWrap = false) }
                        )
                    }
                }

                // Offline PIN protection controls
                if (mode == ExportTransferMode.OfflineQr) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text("Encrypt QR with 6-digit PIN", style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                            Text(
                                "PBKDF2 + AES-256-GCM protects offline QR even if photographed.",
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                        Switch(checked = usePin, onCheckedChange = { usePin = it })
                    }
                    if (usePin) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            OutlinedTextField(
                                value = pinCode,
                                onValueChange = { if (it.length <= 12) pinCode = it },
                                label = { Text("Transfer PIN") },
                                singleLine = true,
                                textStyle = LocalTextStyle.current.copy(
                                    fontFamily = FontFamily.Monospace,
                                    fontWeight = FontWeight.Bold
                                ),
                                modifier = Modifier.weight(1f)
                            )
                            IconButton(onClick = { pinCode = Random.nextInt(100000, 999999).toString() }) {
                                Icon(Icons.Default.Refresh, contentDescription = "New random PIN")
                            }
                        }
                    }
                }

                // Credentials toggle (OAuth access_token is always stripped; only refresh_token & password exported)
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            "Include passwords & OAuth refresh tokens",
                            style = MaterialTheme.typography.bodyMedium,
                            fontWeight = FontWeight.Medium
                        )
                        Text(
                            if (includeCredentials) "Transfers full sign-in (short-lived access tokens auto-omitted)."
                            else "Safe mode: exports server hosts & settings without secrets.",
                            style = MaterialTheme.typography.labelSmall,
                            color = if (includeCredentials && mode == ExportTransferMode.OfflineQr && !usePin)
                                MaterialTheme.colorScheme.error
                            else MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                    Switch(
                        checked = includeCredentials,
                        onCheckedChange = { includeCredentials = it }
                    )
                }

                // Copy / Share actions
                val copyableText = when (mode) {
                    ExportTransferMode.LanEncrypted -> lanSession?.pairUri.orEmpty()
                    ExportTransferMode.OfflineQr -> offlineFrames.joinToString("\n")
                }
                if (copyableText.isNotEmpty()) {
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        FilledTonalButton(
                            onClick = {
                                clipboard.setText(AnnotatedString(copyableText))
                                state.snackbarMessage = if (mode == ExportTransferMode.LanEncrypted)
                                    "Copied one-time burnmail://pair link"
                                else if (offlineFrames.size > 1)
                                    "Copied all ${offlineFrames.size} burnmail:// frames"
                                else
                                    "Copied burnmail:// config link"
                            }
                        ) {
                            Icon(Icons.Default.ContentCopy, contentDescription = null, modifier = Modifier.size(16.dp))
                            Spacer(Modifier.width(6.dp))
                            Text(
                                if (mode == ExportTransferMode.OfflineQr && offlineFrames.size > 1) "Copy All Frames"
                                else "Copy Link",
                                maxLines = 1,
                                softWrap = false
                            )
                        }
                        OutlinedButton(
                            onClick = {
                                val shared = PlatformServices.shareText("BurnMail Config", copyableText)
                                if (!shared) clipboard.setText(AnnotatedString(copyableText))
                                state.snackbarMessage = if (PlatformServices.platformName == "Android")
                                    "Sharing burnmail:// link"
                                else
                                    "Copied burnmail:// link to clipboard"
                            }
                        ) {
                            Icon(Icons.Default.Share, contentDescription = null, modifier = Modifier.size(16.dp))
                            Spacer(Modifier.width(6.dp))
                            Text("Share", maxLines = 1, softWrap = false)
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(if (style == MaterialDesignStyle.M2Classic) "DONE" else "Done")
            }
        }
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ImportConfigDialog(
    state: BurnMailState,
    onDismiss: () -> Unit
) {
    val style = LocalMaterialDesignStyle.current
    val clipboard = LocalClipboardManager.current
    val payload = state.pendingImportPayload
    val collectingFrames = state.offlineTotalFrames > 0 && state.collectedOfflineFrames.isNotEmpty()
    val allFramesCollected = collectingFrames && state.collectedOfflineFrames.size >= state.offlineTotalFrames

    var rawLink by remember { mutableStateOf("") }
    var parseError by remember { mutableStateOf<String?>(null) }
    var pinInput by remember { mutableStateOf("") }
    var importAccounts by remember(payload) { mutableStateOf(payload?.accounts?.isNotEmpty() == true) }
    var importSettings by remember(payload) { mutableStateOf(payload?.settings != null) }

    val dialogTitle = when {
        state.lanFetchBusy -> "Decrypting LAN Transfer..."
        state.lanFetchError != null -> "LAN Pairing Failed"
        payload != null -> "Confirm Config Import"
        allFramesCollected && state.offlineNeedsPin -> "Enter Transfer PIN"
        collectingFrames -> "Scanning Multi-Part QR (${state.collectedOfflineFrames.size}/${state.offlineTotalFrames})"
        else -> "Import Config"
    }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(28.dp),
        containerColor = if (style == MaterialDesignStyle.M2Classic) {
            if (LocalIsDarkTheme.current) m2DarkSurfaceColor(24.dp) else Color.White
        } else {
            MaterialTheme.colorScheme.surfaceContainerHigh
        },
        icon = { Icon(Icons.Default.QrCodeScanner, contentDescription = null) },
        title = { Text(dialogTitle) },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(max = 520.dp)
                    .verticalScroll(rememberScrollState())
            ) {
                when {
                    // 1. Active LAN AES-256-GCM fetch in progress
                    state.lanFetchBusy -> {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(12.dp),
                            modifier = Modifier.fillMaxWidth().padding(vertical = 12.dp)
                        ) {
                            if (style == MaterialDesignStyle.M3Expressive) {
                                ExpressiveLoadingIndicator(size = 36.dp)
                            } else {
                                CircularProgressIndicator(modifier = Modifier.size(28.dp))
                            }
                            Text(
                                "Fetching one-time AES-256-GCM encrypted config from local network...",
                                style = MaterialTheme.typography.bodyMedium
                            )
                        }
                    }

                    // 2. LAN fetch failed (offer Retry or fallback to manual/offline)
                    state.lanFetchError != null -> {
                        Surface(
                            color = MaterialTheme.colorScheme.errorContainer,
                            shape = RoundedCornerShape(12.dp),
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            Text(
                                state.lanFetchError!!,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onErrorContainer,
                                modifier = Modifier.padding(12.dp)
                            )
                        }
                        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            state.pendingLanPairUri?.let { retryUri ->
                                FilledTonalButton(onClick = { state.fetchLanPairingUri(retryUri) }) {
                                    Text("Retry LAN Fetch", maxLines = 1, softWrap = false)
                                }
                            }
                            OutlinedButton(onClick = { state.resetImportTransferState() }) {
                                Text("Paste / Offline Mode", maxLines = 1, softWrap = false)
                            }
                        }
                    }

                    // 3. All offline frames collected and PIN is required
                    payload == null && allFramesCollected && state.offlineNeedsPin -> {
                        Text(
                            "All ${state.offlineTotalFrames} QR frame(s) received & SHA-256 verified. Enter the 6-digit Transfer PIN shown on the exporting device:",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                        OutlinedTextField(
                            value = pinInput,
                            onValueChange = { pinInput = it; state.offlinePinError = null },
                            label = { Text("Transfer PIN") },
                            singleLine = true,
                            textStyle = LocalTextStyle.current.copy(
                                fontFamily = FontFamily.Monospace,
                                fontWeight = FontWeight.Bold
                            ),
                            modifier = Modifier.fillMaxWidth()
                        )
                        state.offlinePinError?.let { err ->
                            Text(err, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                        }
                        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Button(
                                onClick = { state.unlockOfflineFramesWithPin(pinInput.trim()) },
                                enabled = pinInput.isNotBlank()
                            ) {
                                Icon(Icons.Default.Lock, contentDescription = null, modifier = Modifier.size(16.dp))
                                Spacer(Modifier.width(6.dp))
                                Text("Unlock & Preview", maxLines = 1, softWrap = false)
                            }
                            OutlinedButton(onClick = { state.resetImportTransferState() }) {
                                Text("Reset", maxLines = 1, softWrap = false)
                            }
                        }
                    }

                    // 4. Waiting for additional multi-part offline QR frames OR fresh manual entry
                    payload == null -> {
                        if (collectingFrames) {
                            val progress = state.collectedOfflineFrames.size.toFloat() / state.offlineTotalFrames.coerceAtLeast(1)
                            if (style == MaterialDesignStyle.M3Expressive) {
                                ExpressiveWavyLinearProgressIndicator(
                                    progress = progress,
                                    modifier = Modifier.fillMaxWidth()
                                )
                            } else {
                                LinearProgressIndicator(
                                    progress = { progress },
                                    modifier = Modifier.fillMaxWidth()
                                )
                            }
                            Text(
                                "Collected ${state.collectedOfflineFrames.size} of ${state.offlineTotalFrames} QR frames (ID: ${state.offlineTransferId}). Scan or paste the remaining frames in any order.",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        } else {
                            Text(
                                "Scan a BurnMail QR code with your phone camera (supports one-time LAN AES-256-GCM pairing and multi-part offline QR), or paste burnmail:// links below.",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }

                        if (PlatformServices.platformName == "Android") {
                            FilledTonalButton(
                                onClick = {
                                    val launched = PlatformServices.openSystemQrScanner()
                                    if (!launched) {
                                        state.snackbarMessage = "Point your system camera at the BurnMail QR code."
                                    }
                                },
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Icon(Icons.Default.QrCodeScanner, contentDescription = null, modifier = Modifier.size(18.dp))
                                Spacer(Modifier.width(8.dp))
                                Text(
                                    if (collectingFrames) "Scan Next QR Frame" else "Open Camera / QR Scanner",
                                    maxLines = 1,
                                    softWrap = false
                                )
                            }
                        }

                        OutlinedTextField(
                            value = rawLink,
                            onValueChange = {
                                rawLink = it
                                parseError = null
                            },
                            label = { Text("burnmail://pair?... or burnmail://import?...") },
                            placeholder = { Text("Paste link(s) here") },
                            minLines = 2,
                            maxLines = 4,
                            modifier = Modifier.fillMaxWidth()
                        )

                        parseError?.let { err ->
                            Text(err, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                        }

                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            verticalArrangement = Arrangement.spacedBy(8.dp)
                        ) {
                            OutlinedButton(
                                onClick = {
                                    val clip = clipboard.getText()?.text?.trim().orEmpty()
                                    if (clip.isEmpty()) {
                                        parseError = "Clipboard is empty"
                                    } else {
                                        rawLink = clip
                                        parseError = null
                                    }
                                }
                            ) {
                                Text("Paste Clipboard", maxLines = 1, softWrap = false)
                            }
                            Button(
                                onClick = {
                                    val trimmed = rawLink.trim()
                                    if (!trimmed.startsWith("burnmail://", ignoreCase = true)) {
                                        parseError = "Link must start with burnmail://"
                                    } else {
                                        rawLink = ""
                                        parseError = null
                                        state.handleIncomingDeepLink(trimmed)
                                    }
                                },
                                enabled = rawLink.isNotBlank()
                            ) {
                                Text(if (collectingFrames) "Add Frame" else "Preview Import", maxLines = 1, softWrap = false)
                            }
                            if (collectingFrames) {
                                TextButton(onClick = { state.resetImportTransferState() }) {
                                    Text("Reset", maxLines = 1, softWrap = false)
                                }
                            }
                        }
                    }

                    // 5. Verified & decrypted payload confirmation preview
                    else -> {
                        if (payload.includesCredentials) {
                            Surface(
                                color = MaterialTheme.colorScheme.tertiaryContainer,
                                shape = RoundedCornerShape(12.dp),
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                    modifier = Modifier.padding(10.dp)
                                ) {
                                    Icon(
                                        Icons.Default.Warning,
                                        contentDescription = null,
                                        tint = MaterialTheme.colorScheme.onTertiaryContainer,
                                        modifier = Modifier.size(18.dp)
                                    )
                                    Text(
                                        "This transfer includes account passwords or OAuth refresh tokens. Verify it came from your own device.",
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.onTertiaryContainer
                                    )
                                }
                            }
                        }

                        if (payload.accounts.isNotEmpty()) {
                            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                                Checkbox(checked = importAccounts, onCheckedChange = { importAccounts = it })
                                Text(
                                    "Accounts (${payload.accounts.size})",
                                    style = MaterialTheme.typography.titleSmall,
                                    fontWeight = FontWeight.Bold
                                )
                            }
                            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                                for (acc in payload.accounts) {
                                    val hasSecret = acc.password.isNotEmpty() || acc.refreshToken.isNotEmpty() || acc.accessToken.isNotEmpty()
                                    Surface(
                                        color = MaterialTheme.colorScheme.surfaceContainerLow,
                                        shape = RoundedCornerShape(12.dp),
                                        modifier = Modifier.fillMaxWidth()
                                    ) {
                                        Row(
                                            verticalAlignment = Alignment.CenterVertically,
                                            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp)
                                        ) {
                                            Icon(
                                                Icons.Default.CheckCircle,
                                                contentDescription = null,
                                                tint = MaterialTheme.colorScheme.primary,
                                                modifier = Modifier.size(18.dp)
                                            )
                                            Spacer(Modifier.width(8.dp))
                                            Column(modifier = Modifier.weight(1f)) {
                                                Text(
                                                    acc.email.ifEmpty { acc.accountId },
                                                    style = MaterialTheme.typography.bodyMedium,
                                                    fontWeight = FontWeight.Medium,
                                                    maxLines = 1,
                                                    overflow = TextOverflow.Ellipsis
                                                )
                                                Text(
                                                    buildString {
                                                        append(acc.imapHost.ifEmpty { "Default server" })
                                                        if (acc.authKind == AuthKinds.OAUTH2_XOAUTH2) append(" · OAuth 2.0")
                                                        append(if (hasSecret) " · With credentials" else " · No credentials")
                                                    },
                                                    style = MaterialTheme.typography.labelSmall,
                                                    color = MaterialTheme.colorScheme.onSurfaceVariant
                                                )
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        payload.settings?.let { s ->
                            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                                Checkbox(checked = importSettings, onCheckedChange = { importSettings = it })
                                Text(
                                    "App Settings",
                                    style = MaterialTheme.typography.titleSmall,
                                    fontWeight = FontWeight.Bold
                                )
                            }
                            Surface(
                                color = MaterialTheme.colorScheme.surfaceContainerLow,
                                shape = RoundedCornerShape(12.dp),
                                modifier = Modifier.fillMaxWidth()
                            ) {
                                Text(
                                    "Style: ${s.designStyle} · Theme: ${s.themeMode} · Refresh: ${formatAutoRefreshLabel(s.autoRefreshMinutes)} · Keep-Alive: ${if (s.keepAliveEnabled) "On" else "Off"}",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.padding(12.dp)
                                )
                            }
                        }
                    }
                }
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) {
                Text(if (style == MaterialDesignStyle.M2Classic) "CANCEL" else "Cancel")
            }
        },
        confirmButton = {
            if (payload != null) {
                Button(
                    onClick = {
                        state.applyImportedConfig(
                            payload = payload,
                            importAccounts = importAccounts,
                            importSettings = importSettings
                        )
                    },
                    enabled = (importAccounts && payload.accounts.isNotEmpty()) ||
                        (importSettings && payload.settings != null)
                ) {
                    Text(if (style == MaterialDesignStyle.M2Classic) "IMPORT" else "Import Now")
                }
            }
        }
    )
}
