package top.lincube.burnmail.ui

import androidx.compose.runtime.*
import kotlinx.coroutines.*
import top.lincube.burnmail.core.*

enum class MailFilter { All, Unread, Flagged }
enum class ComposeFormat { Markdown, Typst, Plain }
enum class CompactPane { List, Drafts, Settings, Reading, Compose }

data class NavSelection(
    val isUnified: Boolean = true,
    val accountId: String = "",
    val folderId: String = "INBOX",
    val label: String = "All Inboxes",
    val isLocalDrafts: Boolean = false
)

class BurnMailState(private val scope: CoroutineScope) {
    val bridge: BurnMailBridge = PlatformServices.createBridge()

    var settings by mutableStateOf(PlatformServices.loadSettings())
        private set
    var accounts by mutableStateOf(PlatformServices.loadAccounts())
        private set
    var foldersByAccount by mutableStateOf<Map<String, List<FolderInfo>>>(emptyMap())
        private set
    var activeNav by mutableStateOf(NavSelection())
        private set

    var filter by mutableStateOf(MailFilter.All)
    var searchQuery by mutableStateOf("")
    var messages by mutableStateOf<List<MessageSummary>>(emptyList())
        private set

    var activeMessage by mutableStateOf<MessageDetail?>(null)
        private set
    var activeInlineAssets by mutableStateOf<Map<String, ByteArray>>(emptyMap())
        private set
    var loadingMessage by mutableStateOf(false)
        private set

    var composeOpen by mutableStateOf(false)
    var composeFromIndex by mutableStateOf(0)
    var composeTo by mutableStateOf("")
    var composeSubject by mutableStateOf("")
    var composeBody by mutableStateOf("")
    var composeFormat by mutableStateOf(ComposeFormat.Markdown)
    var composePreview by mutableStateOf(false)
    var composePreviewHtml by mutableStateOf("")
    var composePreviewAssets by mutableStateOf<Map<String, ByteArray>>(emptyMap())
    var composeAttachments by mutableStateOf<List<DraftAttachment>>(emptyList())
    var composeInReplyTo by mutableStateOf("")
    var activeDraftId by mutableStateOf("")
        private set
    var localDrafts by mutableStateOf<List<LocalDraftSummary>>(emptyList())
        private set
    var savingDraft by mutableStateOf(false)
        private set

    var inlineReplyOpen by mutableStateOf(false)
    var inlineReplyBody by mutableStateOf("")

    var compactPane by mutableStateOf(CompactPane.List)
    private var paneBeforeCompose: CompactPane = CompactPane.List
    var settingsOpen by mutableStateOf(false)
    var exportQrDialogOpen by mutableStateOf(false)
    var importDialogOpen by mutableStateOf(false)
    var pendingImportPayload by mutableStateOf<BurnMailConfigPayload?>(null)
    var pendingLanPairUri by mutableStateOf<String?>(null)
    var lanFetchBusy by mutableStateOf(false)
    var lanFetchError by mutableStateOf<String?>(null)
    var collectedOfflineFrames by mutableStateOf<Map<Int, String>>(emptyMap())
    var offlineTransferId by mutableStateOf("")
    var offlineTotalFrames by mutableStateOf(0)
    var offlineNeedsPin by mutableStateOf(false)
    var offlinePinError by mutableStateOf<String?>(null)

    var syncing by mutableStateOf(false)
        private set
    var sending by mutableStateOf(false)
        private set
    var oauthBusy by mutableStateOf(false)
        private set
    var statusText by mutableStateOf("Ready")
        private set
    var snackbarMessage by mutableStateOf<String?>(null)

    private var autoRefreshJob: Job? = null
    private var idleSyncDebounceJob: Job? = null
    private val activeWatches = HashMap<String, Long>()
    private var clientOpen = false
    private var currentDirectProxy = false

    val filteredMessages: List<MessageSummary>
        get() {
            val q = searchQuery.trim().lowercase()
            return messages.filter { m ->
                val unread = (m.flags and MailFlags.SEEN) == 0
                val flagged = (m.flags and MailFlags.FLAGGED) != 0
                val passFilter = when (filter) {
                    MailFilter.All -> true
                    MailFilter.Unread -> unread
                    MailFilter.Flagged -> flagged
                }
                val passSearch = q.isEmpty() ||
                    m.subject.lowercase().contains(q) ||
                    m.fromName.lowercase().contains(q) ||
                    m.fromEmail.lowercase().contains(q) ||
                    m.snippet.lowercase().contains(q)
                passFilter && passSearch
            }
        }

    fun start() {
        bridge.onTokenRefreshed = { accId, at, rt, exp ->
            scope.launch(Dispatchers.Main) {
                val updated = accounts.map { a ->
                    if (a.accountId == accId) {
                        a.copy(
                            accessToken = at.ifEmpty { a.accessToken },
                            refreshToken = rt.ifEmpty { a.refreshToken },
                            tokenExpiresAtMs = if (exp > 0) exp else a.tokenExpiresAtMs
                        )
                    } else a
                }
                accounts = updated
                PlatformServices.saveAccounts(updated)
            }
        }

        bridge.onWatchEvent = { accountId, folderId, eventKind ->
            scope.launch(Dispatchers.Main) {
                when (eventKind) {
                    WatchEvents.NEW_MAIL, WatchEvents.FLAGS_CHANGED -> {
                        statusText = if (eventKind == WatchEvents.NEW_MAIL) "New mail · Syncing..." else "Updating flags..."
                        idleSyncDebounceJob?.cancel()
                        idleSyncDebounceJob = scope.launch {
                            delay(250)
                            if (!clientOpen) return@launch
                            withContext(PlatformServices.ioDispatcher) {
                                bridge.syncFolder(accountId, folderId, 50)
                            }
                            refreshMessageList()
                            statusText = "Live · IMAP IDLE"
                            if (eventKind == WatchEvents.NEW_MAIL) {
                                val email = accounts.firstOrNull { it.accountId == accountId }?.email ?: accountId
                                snackbarMessage = "New mail received ($email)"
                                PlatformServices.showNotification("New Mail in BurnMail", "$email ($folderId)")
                            }
                        }
                    }
                    WatchEvents.DISCONNECTED -> {
                        if (accounts.isNotEmpty()) {
                            statusText = "Reconnecting IDLE..."
                        }
                    }
                }
            }
        }

        if (!bridge.isNativeAvailable()) {
            statusText = "Native core library missing"
            snackbarMessage = "burnmail_core native library was not found on ${PlatformServices.platformName}."
            return
        }

        val direct = accounts.firstOrNull()?.directProxy ?: false
        ensureClientOpen(direct)
        accounts.forEach { bridge.accountUpsert(it) }
        refreshLocalDrafts()
        restartAutoRefreshLoop()

        PlatformServices.registerExternalSyncHandler {
            scope.launch(Dispatchers.Main) {
                if (!syncing && accounts.isNotEmpty() && clientOpen) {
                    syncCurrentView()
                }
            }
        }

        if (accounts.isNotEmpty()) {
            statusText = "Live · IMAP IDLE"
            refreshFoldersForAll(refreshRemote = false)
            refreshFoldersForAll(refreshRemote = true)
            refreshMessageList()
            if (messages.isEmpty()) syncCurrentView()
            restartIdleWatches()
        } else {
            statusText = "No account connected"
            syncKeepAliveState()
        }
    }

    fun dispose() {
        PlatformServices.registerExternalSyncHandler(null)
        autoRefreshJob?.cancel()
        idleSyncDebounceJob?.cancel()
        stopIdleWatches()
        bridge.closeClient()
    }

    private fun syncKeepAliveState() {
        val active = settings.keepAliveEnabled && accounts.isNotEmpty()
        val detail = if (accounts.size == 1) {
            "Listening on ${accounts.first().email} · IMAP IDLE"
        } else {
            "Listening on ${accounts.size} accounts · IMAP IDLE"
        }
        PlatformServices.setKeepAliveRunning(active, detail)
    }

    private fun stopIdleWatches() {
        val handles = activeWatches.values.toList()
        activeWatches.clear()
        for (h in handles) {
            bridge.watchFolderStop(h)
        }
    }

    private fun restartIdleWatches() {
        stopIdleWatches()
        if (!clientOpen) {
            syncKeepAliveState()
            return
        }
        for (acc in accounts) {
            val h = bridge.watchFolderStart(acc.accountId, "INBOX")
            if (h != 0L) {
                activeWatches[acc.accountId] = h
            }
        }
        syncKeepAliveState()
    }

    private fun ensureClientOpen(directProxy: Boolean): Boolean {
        if (clientOpen && currentDirectProxy == directProxy) return true
        stopIdleWatches()
        val ok = bridge.openClient(PlatformServices.defaultDbPath(), directProxy)
        clientOpen = ok
        currentDirectProxy = directProxy
        return ok
    }

    fun updateSettings(newSettings: BurnMailSettings) {
        val refreshChanged = settings.autoRefreshMinutes != newSettings.autoRefreshMinutes
        val keepAliveChanged = settings.keepAliveEnabled != newSettings.keepAliveEnabled
        settings = newSettings
        PlatformServices.saveSettings(newSettings)
        if (refreshChanged) restartAutoRefreshLoop()
        if (keepAliveChanged) syncKeepAliveState()
    }

    private fun restartAutoRefreshLoop() {
        autoRefreshJob?.cancel()
        val mins = settings.autoRefreshMinutes
        if (mins <= 0) return
        autoRefreshJob = scope.launch {
            while (isActive) {
                delay(mins * 60_000L)
                if (!syncing && accounts.isNotEmpty() && clientOpen) {
                    syncCurrentView()
                }
            }
        }
    }

    fun selectNav(nav: NavSelection) {
        activeNav = nav
        composeOpen = false
        compactPane = CompactPane.List
        if (nav.isLocalDrafts) {
            refreshLocalDrafts()
        } else {
            refreshMessageList()
        }
    }

    fun refreshLocalDrafts() {
        if (!clientOpen) {
            localDrafts = emptyList()
            return
        }
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.localDraftList("")
            withContext(Dispatchers.Main) {
                res.onSuccess { localDrafts = it }
            }
        }
    }

    fun saveCurrentDraft(closeAfter: Boolean = false) {
        if (savingDraft) return
        if (!clientOpen) ensureClientOpen(accounts.firstOrNull()?.directProxy ?: false)
        val hasContent = composeTo.isNotBlank() || composeSubject.isNotBlank() ||
            composeBody.isNotBlank() || composeAttachments.isNotEmpty()
        if (!hasContent) {
            snackbarMessage = "Draft is empty."
            return
        }
        val fromId = accounts.getOrNull(composeFromIndex.coerceIn(0, (accounts.size - 1).coerceAtLeast(0)))?.accountId ?: ""
        val detail = LocalDraftDetail(
            draftId = activeDraftId,
            accountId = fromId,
            to = composeTo,
            subject = composeSubject,
            body = composeBody,
            format = composeFormat.name.lowercase(),
            inReplyTo = composeInReplyTo,
            attachments = composeAttachments
        )
        savingDraft = true
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.localDraftSave(detail)
            withContext(Dispatchers.Main) {
                savingDraft = false
                res.onSuccess { id ->
                    activeDraftId = id
                    refreshLocalDrafts()
                    snackbarMessage = "Draft saved offline."
                    if (closeAfter) closeCompose()
                }.onFailure { err ->
                    snackbarMessage = err.message ?: "Failed to save draft"
                }
            }
        }
    }

    fun openLocalDraft(draftId: String) {
        if (!clientOpen || draftId.isEmpty()) return
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.localDraftGet(draftId)
            withContext(Dispatchers.Main) {
                res.onSuccess { d ->
                    activeDraftId = d.draftId
                    val accIdx = accounts.indexOfFirst { it.accountId == d.accountId }
                    if (accIdx >= 0) composeFromIndex = accIdx
                    composeTo = d.to
                    composeSubject = d.subject
                    composeBody = d.body
                    composeInReplyTo = d.inReplyTo
                    composeFormat = when (d.format.lowercase()) {
                        "typst" -> ComposeFormat.Typst
                        "plain" -> ComposeFormat.Plain
                        else -> ComposeFormat.Markdown
                    }
                    composeAttachments = d.attachments
                    composePreview = false
                    composePreviewHtml = ""
                    composePreviewAssets = emptyMap()
                    inlineReplyOpen = false
                    if (compactPane != CompactPane.Compose) paneBeforeCompose = compactPane
                    composeOpen = true
                    compactPane = CompactPane.Compose
                }.onFailure { err ->
                    snackbarMessage = err.message ?: "Could not open draft"
                }
            }
        }
    }

    fun deleteLocalDraft(draftId: String) {
        if (!clientOpen || draftId.isEmpty()) return
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.localDraftDelete(draftId)
            withContext(Dispatchers.Main) {
                if (res.isSuccess) {
                    if (activeDraftId == draftId) activeDraftId = ""
                    refreshLocalDrafts()
                    snackbarMessage = "Draft deleted."
                } else {
                    snackbarMessage = res.exceptionOrNull()?.message ?: "Failed to delete draft"
                }
            }
        }
    }

    fun clearAllLocalDrafts() {
        val ids = localDrafts.map { it.draftId }
        if (!clientOpen || ids.isEmpty()) return
        scope.launch(PlatformServices.ioDispatcher) {
            for (id in ids) {
                bridge.localDraftDelete(id)
            }
            withContext(Dispatchers.Main) {
                activeDraftId = ""
                refreshLocalDrafts()
                snackbarMessage = "Cleared ${ids.size} local draft(s)."
            }
        }
    }

    fun refreshFoldersForAll(refreshRemote: Boolean) {
        val list = accounts
        for (acc in list) {
            scope.launch(PlatformServices.ioDispatcher) {
                val res = bridge.listFolders(acc.accountId, refreshRemote)
                res.onSuccess { folders ->
                    if (folders.isNotEmpty() || refreshRemote) {
                        withContext(Dispatchers.Main) {
                            foldersByAccount = foldersByAccount + (acc.accountId to folders)
                        }
                    }
                }
            }
        }
    }

    fun refreshMessageList() {
        if (!clientOpen || accounts.isEmpty()) {
            messages = emptyList()
            return
        }
        val nav = activeNav
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.queryMessages(nav.isUnified, nav.accountId, nav.folderId, "", 150)
            res.onSuccess { list ->
                withContext(Dispatchers.Main) {
                    messages = list
                    activeMessage?.let { cur ->
                        val updated = list.firstOrNull {
                            it.accountId == cur.summary.accountId &&
                                it.folderId == cur.summary.folderId &&
                                it.uid == cur.summary.uid
                        }
                        if (updated != null) activeMessage = cur.copy(summary = updated)
                    }
                }
            }
        }
    }

    fun syncCurrentView() {
        if (!clientOpen || accounts.isEmpty() || syncing) return
        syncing = true
        val nav = activeNav
        statusText = if (nav.isUnified) "Syncing all inboxes..." else "Syncing ${nav.label}..."
        val targets = if (nav.isUnified) accounts.map { it.accountId to "INBOX" }
        else listOf(nav.accountId to nav.folderId)

        scope.launch(PlatformServices.ioDispatcher) {
            var firstErr: String? = null
            for ((aid, fid) in targets) {
                val r = bridge.syncFolder(aid, fid, 30)
                if (r.isFailure && firstErr == null) {
                    firstErr = r.exceptionOrNull()?.message ?: "Sync failed"
                }
            }
            withContext(Dispatchers.Main) {
                syncing = false
                refreshMessageList()
                if (firstErr != null) {
                    statusText = "Sync warning"
                    snackbarMessage = firstErr
                } else {
                    statusText = "Up to date"
                }
            }
        }
    }

    fun openMessage(summary: MessageSummary) {
        composeOpen = false
        inlineReplyOpen = false
        compactPane = CompactPane.Reading
        loadingMessage = true
        activeInlineAssets = emptyMap()
        activeMessage = MessageDetail(summary = summary, bodyPlain = "Loading message...")

        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.fetchMessage(summary.accountId, summary.folderId, summary.uid)
            res.onSuccess { detail ->
                withContext(Dispatchers.Main) {
                    loadingMessage = false
                    activeMessage = detail
                }
                val cidParts = detail.inlineCidParts()
                if (cidParts.isNotEmpty()) {
                    val map = HashMap<String, ByteArray>()
                    for ((partId, cid) in cidParts) {
                        bridge.fetchAttachment(summary.accountId, summary.folderId, summary.uid, partId)
                            .onSuccess { bytes -> if (bytes.isNotEmpty()) map[cid] = bytes }
                    }
                    if (map.isNotEmpty()) {
                        withContext(Dispatchers.Main) {
                            if (activeMessage?.summary?.uid == summary.uid) {
                                activeInlineAssets = map
                            }
                        }
                    }
                }
            }.onFailure { err ->
                withContext(Dispatchers.Main) {
                    loadingMessage = false
                    snackbarMessage = err.message ?: "Failed to load message"
                }
            }
        }
    }

    fun toggleFlag(summary: MessageSummary, flag: Int) {
        if (!clientOpen) return
        val hasIt = (summary.flags and flag) != 0
        val add = if (hasIt) 0 else flag
        val rem = if (hasIt) flag else 0
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.setMessageFlags(summary.accountId, summary.folderId, summary.uid, add, rem)
            withContext(Dispatchers.Main) {
                if (res.isSuccess) {
                    refreshMessageList()
                } else {
                    snackbarMessage = res.exceptionOrNull()?.message ?: "Flag update failed"
                }
            }
        }
    }

    fun downloadAndSaveAttachment(att: AttachmentMeta) {
        val msg = activeMessage?.summary ?: return
        statusText = "Downloading ${att.filename}..."
        scope.launch(PlatformServices.ioDispatcher) {
            val fetchRes = bridge.fetchAttachment(msg.accountId, msg.folderId, msg.uid, att.partId)
            fetchRes.onSuccess { bytes ->
                val saveRes = PlatformServices.saveAttachmentBytes(att.filename.ifEmpty { "attachment.bin" }, bytes)
                withContext(Dispatchers.Main) {
                    if (saveRes.isSuccess) {
                        statusText = "Attachment saved"
                        snackbarMessage = "Saved ${att.filename}"
                    } else {
                        val em = saveRes.exceptionOrNull()?.message
                        statusText = "Ready"
                        if (em != "Cancelled") snackbarMessage = em ?: "Save failed"
                    }
                }
            }.onFailure { err ->
                withContext(Dispatchers.Main) {
                    statusText = "Download failed"
                    snackbarMessage = err.message ?: "Download failed"
                }
            }
        }
    }

    fun openCompose(
        to: String = "",
        subject: String = "",
        inReplyTo: String = "",
        format: ComposeFormat? = null,
        initialBody: String = ""
    ) {
        composeTo = to
        composeSubject = subject
        composeBody = initialBody
        composeInReplyTo = inReplyTo
        activeDraftId = ""
        if (format != null) composeFormat = format
        composeAttachments = emptyList()
        composePreview = false
        composePreviewHtml = ""
        composePreviewAssets = emptyMap()
        inlineReplyOpen = false
        if (compactPane != CompactPane.Compose) paneBeforeCompose = compactPane
        composeOpen = true
        compactPane = CompactPane.Compose
    }

    fun forwardMessage(detail: MessageDetail) {
        val s = detail.summary
        val subj = if (s.subject.startsWith("Fwd:", ignoreCase = true)) s.subject else "Fwd: ${s.subject}"
        val quoted = buildString {
            append("\n\n---------- Forwarded message ----------\n")
            append("From: ")
            if (s.fromName.isNotEmpty()) append("${s.fromName} <${s.fromEmail}>") else append(s.fromEmail)
            append("\nSubject: ${s.subject}\n\n")
            append(detail.bodyPlain.ifBlank { s.snippet })
        }
        openCompose(to = "", subject = subj, initialBody = quoted)
    }

    fun closeCompose() {
        composeOpen = false
        compactPane = when (paneBeforeCompose) {
            CompactPane.Drafts -> CompactPane.Drafts
            CompactPane.Reading -> if (activeMessage != null) CompactPane.Reading else CompactPane.List
            CompactPane.Settings -> CompactPane.Settings
            else -> CompactPane.List
        }
    }

    fun pickComposeAttachments() {
        scope.launch {
            val picked = PlatformServices.pickFilesToAttach()
            if (picked.isNotEmpty()) {
                composeAttachments = composeAttachments + picked
            }
        }
    }

    fun removeComposeAttachment(index: Int) {
        if (index in composeAttachments.indices) {
            composeAttachments = composeAttachments.filterIndexed { i, _ -> i != index }
        }
    }

    fun refreshComposePreview(darkTheme: Boolean) {
        val src = composeBody.ifEmpty { "*Nothing to preview yet...*" }
        val fmt = composeFormat
        if (fmt == ComposeFormat.Plain) {
            composePreviewHtml = "<html><body style='font-family:sans-serif;font-size:15px;line-height:1.6'>" +
                escapeHtml(src) + "</body></html>"
            composePreviewAssets = emptyMap()
            return
        }
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.compileCompose(src, isTypst = fmt == ComposeFormat.Typst, darkTheme = darkTheme)
            withContext(Dispatchers.Main) {
                res.onSuccess { compiled ->
                    composePreviewHtml = compiled.html
                    composePreviewAssets = compiled.inlineAssets
                        .filter { !it.contentId.isNullOrEmpty() }
                        .associate { it.contentId!! to it.bytes }
                }.onFailure { err ->
                    composePreviewHtml = "<html><body style='color:#c62828;font-family:sans-serif'>${escapeHtml(err.message ?: "Compile error")}</body></html>"
                    composePreviewAssets = emptyMap()
                }
            }
        }
    }

    fun sendComposedMail() {
        if (sending) return
        if (accounts.isEmpty()) {
            snackbarMessage = "Add an account in Settings before sending."
            settingsOpen = true
            return
        }
        val to = composeTo.trim()
        if (to.isEmpty()) {
            snackbarMessage = "Enter a recipient email address."
            return
        }
        val from = accounts[composeFromIndex.coerceIn(0, accounts.lastIndex)]
        val subj = composeSubject
        val body = composeBody
        val fmt = composeFormat
        val replyTo = composeInReplyTo
        val userAtts = composeAttachments

        sending = true
        statusText = "Sending..."
        scope.launch(PlatformServices.ioDispatcher) {
            val allAtts = ArrayList<OutgoingAttachment>()
            var htmlBody: String? = null
            var plainBody = body

            if (fmt != ComposeFormat.Plain) {
                bridge.compileCompose(body, isTypst = fmt == ComposeFormat.Typst, darkTheme = false)
                    .onSuccess { compiled ->
                        htmlBody = compiled.html
                        if (compiled.plainText.isNotEmpty()) plainBody = compiled.plainText
                        allAtts.addAll(compiled.inlineAssets)
                    }
            }
            for (ua in userAtts) {
                allAtts.add(OutgoingAttachment(ua.filename, ua.mimeType, null, false, ua.bytes))
            }

            val res = bridge.sendMessage(
                from.accountId, to, subj, plainBody, htmlBody,
                replyTo.ifEmpty { null }, allAtts
            )
            withContext(Dispatchers.Main) {
                sending = false
                if (res.isSuccess) {
                    statusText = "Sent"
                    if (activeDraftId.isNotEmpty()) {
                        val delId = activeDraftId
                        activeDraftId = ""
                        scope.launch(PlatformServices.ioDispatcher) {
                            bridge.localDraftDelete(delId)
                            withContext(Dispatchers.Main) { refreshLocalDrafts() }
                        }
                    }
                    composeAttachments = emptyList()
                    closeCompose()
                    snackbarMessage = "Message sent via SMTP."
                } else {
                    statusText = "Send failed"
                    snackbarMessage = res.exceptionOrNull()?.message ?: "Send failed"
                }
            }
        }
    }

    fun sendInlineReply() {
        val msg = activeMessage?.summary ?: return
        val body = inlineReplyBody.trim()
        if (sending || body.isEmpty()) return
        val subj = if (msg.subject.startsWith("Re:", ignoreCase = true)) msg.subject else "Re: ${msg.subject}"

        sending = true
        statusText = "Sending reply..."
        scope.launch(PlatformServices.ioDispatcher) {
            var htmlBody: String? = null
            var plainBody = body
            val allAtts = ArrayList<OutgoingAttachment>()
            bridge.compileCompose(body, isTypst = false, darkTheme = false).onSuccess { c ->
                htmlBody = c.html
                if (c.plainText.isNotEmpty()) plainBody = c.plainText
                allAtts.addAll(c.inlineAssets)
            }
            val res = bridge.sendMessage(
                msg.accountId, msg.fromEmail, subj, plainBody, htmlBody,
                msg.messageId.ifEmpty { null }, allAtts
            )
            withContext(Dispatchers.Main) {
                sending = false
                if (res.isSuccess) {
                    inlineReplyOpen = false
                    inlineReplyBody = ""
                    statusText = "Reply sent"
                    snackbarMessage = "Reply delivered."
                } else {
                    statusText = "Send failed"
                    snackbarMessage = res.exceptionOrNull()?.message ?: "Reply failed"
                }
            }
        }
    }

    fun addManualAccount(
        email: String,
        password: String,
        imapHost: String,
        smtpHost: String,
        directProxy: Boolean
    ) {
        val cleanEmail = email.trim()
        val cleanImap = imapHost.trim()
        val cleanSmtp = smtpHost.trim().ifEmpty { cleanImap }
        if (cleanEmail.isEmpty() || password.isEmpty() || cleanImap.isEmpty()) {
            snackbarMessage = "Please fill Email, Password, and IMAP Host."
            return
        }
        val acc = SavedAccount(
            accountId = cleanEmail,
            email = cleanEmail,
            displayName = cleanEmail.substringBefore('@'),
            provider = ProviderKinds.IMAP_SMTP,
            authKind = AuthKinds.PASSWORD,
            password = password,
            imapHost = cleanImap,
            imapPort = 993,
            smtpHost = cleanSmtp,
            smtpPort = 465,
            directProxy = directProxy
        )
        ensureClientOpen(directProxy)
        accounts.forEach { bridge.accountUpsert(it) }
        val res = bridge.accountUpsert(acc)
        if (res.isSuccess) {
            val next = accounts.filterNot { it.accountId == acc.accountId } + acc
            accounts = next
            PlatformServices.saveAccounts(next)
            refreshFoldersForAll(refreshRemote = true)
            syncCurrentView()
            restartIdleWatches()
            snackbarMessage = "Connected ${acc.email}"
        } else {
            snackbarMessage = res.exceptionOrNull()?.message ?: "Failed to add account"
        }
    }

    fun startOutlookOAuth(directProxy: Boolean) {
        if (oauthBusy) {
            snackbarMessage = "Outlook sign-in is already waiting in your browser."
            return
        }
        oauthBusy = true
        statusText = "Waiting for Outlook sign-in..."
        scope.launch(PlatformServices.ioDispatcher) {
            val startRes = bridge.oauthStartOutlook(directProxy)
            startRes.onFailure { err ->
                withContext(Dispatchers.Main) {
                    oauthBusy = false
                    statusText = "Sign-in failed"
                    snackbarMessage = err.message ?: "Failed to start Outlook sign-in"
                }
                return@launch
            }
            val started = startRes.getOrThrow()
            withContext(Dispatchers.Main) {
                val opened = PlatformServices.openBrowserUrl(started.authUrl)
                if (!opened) snackbarMessage = "Open this URL in browser: ${started.authUrl}"
                else snackbarMessage = "Complete Microsoft sign-in in your browser..."
            }
            val finRes = bridge.oauthFinish(started.handle, 180_000)
            withContext(Dispatchers.Main) {
                oauthBusy = false
                finRes.onSuccess { tok ->
                    val em = tok.email.ifEmpty { "outlook-user@outlook.com" }
                    val acc = SavedAccount(
                        accountId = em,
                        email = em,
                        displayName = tok.displayName.ifEmpty { em.substringBefore('@') },
                        provider = ProviderKinds.OUTLOOK,
                        authKind = AuthKinds.OAUTH2_XOAUTH2,
                        accessToken = tok.accessToken,
                        refreshToken = tok.refreshToken,
                        tokenExpiresAtMs = tok.expiresAtMs,
                        oauthClientId = started.clientId,
                        oauthTenant = started.tenant,
                        imapHost = "outlook.office365.com",
                        imapPort = 993,
                        smtpHost = "smtp-mail.outlook.com",
                        smtpPort = 587,
                        directProxy = directProxy
                    )
                    ensureClientOpen(directProxy)
                    accounts.forEach { bridge.accountUpsert(it) }
                    bridge.accountUpsert(acc)
                    val next = accounts.filterNot { it.accountId == acc.accountId } + acc
                    accounts = next
                    PlatformServices.saveAccounts(next)
                    refreshFoldersForAll(refreshRemote = true)
                    syncCurrentView()
                    restartIdleWatches()
                    statusText = "Live · IMAP IDLE"
                    snackbarMessage = "Signed in as ${acc.email}"
                }.onFailure { err ->
                    statusText = "Sign-in failed"
                    snackbarMessage = err.message ?: "Outlook sign-in failed"
                }
            }
        }
    }

    fun removeAccount(accountId: String) {
        if (clientOpen) bridge.accountRemove(accountId)
        val next = accounts.filterNot { it.accountId == accountId }
        accounts = next
        PlatformServices.saveAccounts(next)
        foldersByAccount = foldersByAccount - accountId
        if (!activeNav.isUnified && activeNav.accountId == accountId) {
            activeNav = NavSelection()
        }
        refreshMessageList()
        restartIdleWatches()
        snackbarMessage = "Removed $accountId"
    }

    fun emailForAccount(accountId: String): String =
        accounts.firstOrNull { it.accountId == accountId }?.email ?: accountId

    fun buildExportPayloadJson(includeCredentials: Boolean): String =
        BurnMailUriCodec.encodePayloadJson(
            accounts = accounts,
            settings = settings,
            includeCredentials = includeCredentials
        )

    fun buildExportUri(includeCredentials: Boolean): String =
        BurnMailUriCodec.encodeImportUri(
            accounts = accounts,
            settings = settings,
            includeCredentials = includeCredentials
        )

    fun resetImportTransferState() {
        pendingImportPayload = null
        pendingLanPairUri = null
        lanFetchBusy = false
        lanFetchError = null
        collectedOfflineFrames = emptyMap()
        offlineTransferId = ""
        offlineTotalFrames = 0
        offlineNeedsPin = false
        offlinePinError = null
    }

    fun fetchLanPairingUri(pairUri: String) {
        pendingLanPairUri = pairUri
        lanFetchBusy = true
        lanFetchError = null
        pendingImportPayload = null
        settingsOpen = false
        exportQrDialogOpen = false
        importDialogOpen = true

        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.transferLanFetch(pairUri, 6000)
            withContext(Dispatchers.Main) {
                lanFetchBusy = false
                res.onSuccess { jsonStr ->
                    BurnMailUriCodec.parsePayloadJson(jsonStr).onSuccess { payload ->
                        pendingLanPairUri = null
                        lanFetchError = null
                        pendingImportPayload = payload
                    }.onFailure { err ->
                        lanFetchError = err.message ?: "Malformed config payload"
                    }
                }.onFailure { err ->
                    lanFetchError = err.message ?: "Could not connect to LAN pairing host. Make sure both devices are on the same Wi-Fi, or switch to Offline QR."
                }
            }
        }
    }

    fun unlockOfflineFramesWithPin(pin: String) {
        val frames = collectedOfflineFrames.entries.sortedBy { it.key }.map { it.value }
        if (frames.isEmpty()) return
        offlinePinError = null
        scope.launch(PlatformServices.ioDispatcher) {
            val res = bridge.transferOfflineDecode(frames, pin)
            withContext(Dispatchers.Main) {
                res.onSuccess { jsonStr ->
                    BurnMailUriCodec.parsePayloadJson(jsonStr).onSuccess { payload ->
                        collectedOfflineFrames = emptyMap()
                        offlineTransferId = ""
                        offlineTotalFrames = 0
                        offlineNeedsPin = false
                        offlinePinError = null
                        pendingImportPayload = payload
                    }.onFailure { err ->
                        offlinePinError = err.message ?: "Malformed config payload"
                    }
                }.onFailure { err ->
                    offlinePinError = err.message ?: "Wrong PIN or corrupted frames"
                }
            }
        }
    }

    fun handleIncomingDeepLink(rawUri: String) {
        // Support pasting multiple newline-separated frames at once!
        val lines = rawUri.lineSequence().map { it.trim() }.filter { it.isNotEmpty() }.toList()
        if (lines.size > 1 && lines.all { it.startsWith("burnmail://", ignoreCase = true) }) {
            for (ln in lines) handleSingleDeepLink(ln)
            return
        }
        handleSingleDeepLink(rawUri)
    }

    private fun handleSingleDeepLink(rawUri: String) {
        val parsed = BurnMailUriCodec.parseUri(rawUri)
        parsed.onSuccess { action ->
            when (action) {
                is BurnMailDeepLink.LanPair -> {
                    resetImportTransferState()
                    fetchLanPairingUri(action.rawUri)
                }
                is BurnMailDeepLink.OfflineFrame -> {
                    settingsOpen = false
                    exportQrDialogOpen = false
                    importDialogOpen = true
                    pendingLanPairUri = null
                    lanFetchError = null

                    if (offlineTransferId.isNotEmpty() && offlineTransferId != action.transferId) {
                        collectedOfflineFrames = emptyMap()
                        offlinePinError = null
                    }
                    offlineTransferId = action.transferId
                    offlineTotalFrames = action.total
                    offlineNeedsPin = action.encrypted
                    val updated = collectedOfflineFrames + (action.index to action.rawUri)
                    collectedOfflineFrames = updated

                    if (updated.size >= action.total) {
                        if (action.encrypted) {
                            snackbarMessage = "All ${action.total} frame(s) collected — enter PIN to unlock"
                        } else {
                            unlockOfflineFramesWithPin("")
                        }
                    } else {
                        snackbarMessage = "Collected QR frame ${updated.size} / ${action.total} — scan next frame"
                    }
                }
                is BurnMailDeepLink.ImportConfig -> {
                    resetImportTransferState()
                    pendingImportPayload = action.payload
                    settingsOpen = false
                    exportQrDialogOpen = false
                    importDialogOpen = true
                }
                is BurnMailDeepLink.Compose -> {
                    openCompose(to = action.to, subject = action.subject)
                    if (action.body.isNotEmpty()) composeBody = action.body
                    snackbarMessage = "Opened compose from burnmail:// link"
                }
            }
        }.onFailure { err ->
            snackbarMessage = err.message ?: "Invalid burnmail:// link"
        }
    }

    fun applyImportedConfig(
        payload: BurnMailConfigPayload,
        importAccounts: Boolean,
        importSettings: Boolean
    ) {
        var appliedSettings = false
        var importedCount = 0

        if (importSettings && payload.settings != null) {
            val nextSettings = BurnMailUriCodec.toSettings(payload.settings, settings)
            updateSettings(nextSettings)
            appliedSettings = true
        }

        if (importAccounts && payload.accounts.isNotEmpty()) {
            val merged = accounts.toMutableList()
            val addedOrUpdated = ArrayList<SavedAccount>(payload.accounts.size)
            for (dto in payload.accounts) {
                val cleanEmail = dto.email.trim().ifEmpty { dto.accountId.trim() }
                if (cleanEmail.isEmpty()) continue
                val existingIdx = merged.indexOfFirst {
                    it.accountId.equals(dto.accountId.ifEmpty { cleanEmail }, ignoreCase = true) ||
                        it.email.equals(cleanEmail, ignoreCase = true)
                }
                val existing = if (existingIdx >= 0) merged[existingIdx] else null
                val converted = BurnMailUriCodec.toSavedAccount(dto, existing)
                if (existingIdx >= 0) merged[existingIdx] = converted else merged.add(converted)
                addedOrUpdated.add(converted)
            }

            if (addedOrUpdated.isNotEmpty()) {
                val direct = merged.firstOrNull()?.directProxy ?: false
                if (bridge.isNativeAvailable()) {
                    ensureClientOpen(direct)
                    merged.forEach { bridge.accountUpsert(it) }
                }
                accounts = merged
                PlatformServices.saveAccounts(merged)
                importedCount = addedOrUpdated.size
                refreshFoldersForAll(refreshRemote = true)
                syncCurrentView()
                restartIdleWatches()
            }
        }

        pendingImportPayload = null
        importDialogOpen = false

        snackbarMessage = when {
            importedCount > 0 && appliedSettings ->
                "Imported $importedCount account(s) & app settings"
            importedCount > 0 ->
                "Imported $importedCount account(s)"
            appliedSettings ->
                "Imported app settings"
            else ->
                "Nothing selected to import"
        }
    }
}
