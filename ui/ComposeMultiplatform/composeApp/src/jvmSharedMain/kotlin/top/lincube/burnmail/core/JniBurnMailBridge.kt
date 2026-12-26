package top.lincube.burnmail.core

import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

class JniBurnMailBridge(private val nativeReady: Boolean) : BurnMailBridge {
    private val json = Json {
        ignoreUnknownKeys = true
        coerceInputValues = true
    }

    @Volatile
    private var clientHandle: Long = 0L

    override var onTokenRefreshed: ((String, String, String, Long) -> Unit)? = null
        set(value) {
            field = value
            BurnMailJni.tokenRefreshListener = value
        }

    override var onWatchEvent: ((String, String, Int) -> Unit)? = null
        set(value) {
            field = value
            BurnMailJni.watchEventListener = value
        }

    @Serializable private data class OkResp(val ok: Boolean = false, val error: String = "")
    @Serializable private data class FoldersResp(val ok: Boolean = false, val error: String = "", val folders: List<FolderInfo> = emptyList())
    @Serializable private data class MessagesResp(val ok: Boolean = false, val error: String = "", val messages: List<MessageSummary> = emptyList())
    @Serializable private data class DetailResp(
        val ok: Boolean = false,
        val error: String = "",
        val summary: MessageSummary = MessageSummary(),
        val bodyPlain: String = "",
        val bodyHtml: String = "",
        val attachments: List<AttachmentMeta> = emptyList()
    )
    @Serializable private data class CompileResp(
        val ok: Boolean = false,
        val error: String = "",
        val html: String = "",
        val plainText: String = "",
        val inlineAssets: List<InlineAssetDto> = emptyList()
    )
    @Serializable private data class OAuthStartResp(
        val ok: Boolean = false,
        val error: String = "",
        val handle: Long = 0L,
        val authUrl: String = "",
        val clientId: String = "",
        val tenant: String = "consumers",
        val port: Int = 0
    )
    @Serializable private data class OAuthFinishResp(
        val ok: Boolean = false,
        val error: String = "",
        val accessToken: String = "",
        val refreshToken: String = "",
        val email: String = "",
        val displayName: String = "",
        val expiresAtMs: Long = 0L
    )
    @Serializable private data class DraftSaveResp(val ok: Boolean = false, val error: String = "", val draftId: String = "")
    @Serializable private data class TransferLanStartResp(val ok: Boolean = false, val error: String = "", val handle: Long = 0L, val pairUri: String = "")
    @Serializable private data class TransferPayloadResp(val ok: Boolean = false, val error: String = "", val payload: String = "")
    @Serializable private data class DraftListResp(val ok: Boolean = false, val error: String = "", val drafts: List<LocalDraftSummary> = emptyList())
    @Serializable private data class DraftAttDto(val filename: String = "attachment.bin", val mimeType: String = "application/octet-stream", val base64: String = "")
    @Serializable private data class DraftGetResp(
        val ok: Boolean = false,
        val error: String = "",
        val draftId: String = "",
        val accountId: String = "",
        val to: String = "",
        val subject: String = "",
        val body: String = "",
        val format: String = "markdown",
        val inReplyTo: String = "",
        val updatedMs: Long = 0L,
        val attachments: List<DraftAttDto> = emptyList()
    )

    override fun isNativeAvailable(): Boolean = nativeReady

    override fun version(): String = if (nativeReady) BurnMailJni.nativeVersion() else "unavailable"

    override fun openClient(dbPath: String, directProxy: Boolean): Boolean {
        if (!nativeReady) return false
        closeClient()
        clientHandle = BurnMailJni.nativeClientCreate(dbPath, directProxy)
        return clientHandle != 0L
    }

    override fun closeClient() {
        val h = clientHandle
        clientHandle = 0L
        if (nativeReady && h != 0L) {
            BurnMailJni.nativeClientDestroy(h)
        }
    }

    override fun accountUpsert(acc: SavedAccount): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val raw = BurnMailJni.nativeAccountUpsert(
            clientHandle, acc.accountId, acc.email, acc.displayName,
            acc.provider, acc.authKind, acc.password, acc.accessToken, acc.refreshToken,
            acc.tokenExpiresAtMs, acc.oauthClientId, acc.oauthTenant,
            acc.imapHost, acc.imapPort, acc.smtpHost, acc.smtpPort
        )
        val resp = json.decodeFromString<OkResp>(raw)
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error.ifEmpty { "Account upsert failed" }))
    }

    override fun accountRemove(accountId: String): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OkResp>(BurnMailJni.nativeAccountRemove(clientHandle, accountId))
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error))
    }

    override fun listFolders(accountId: String, refreshRemote: Boolean): Result<List<FolderInfo>> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<FoldersResp>(BurnMailJni.nativeListFolders(clientHandle, accountId, refreshRemote))
        return if (resp.ok) Result.success(resp.folders) else Result.failure(RuntimeException(resp.error))
    }

    override fun syncFolder(accountId: String, folderId: String, limit: Int): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OkResp>(BurnMailJni.nativeSyncFolder(clientHandle, accountId, folderId, limit))
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error))
    }

    override fun queryMessages(
        unified: Boolean, accountId: String, folderId: String, search: String, limit: Int
    ): Result<List<MessageSummary>> {
        if (!nativeReady || clientHandle == 0L) return Result.success(emptyList())
        val raw = BurnMailJni.nativeQueryMessages(clientHandle, unified, accountId, folderId, search, limit)
        val resp = json.decodeFromString<MessagesResp>(raw)
        return if (resp.ok) Result.success(resp.messages) else Result.failure(RuntimeException(resp.error))
    }

    override fun fetchMessage(accountId: String, folderId: String, uid: String): Result<MessageDetail> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val raw = BurnMailJni.nativeFetchMessage(clientHandle, accountId, folderId, uid)
        val resp = json.decodeFromString<DetailResp>(raw)
        return if (resp.ok) {
            Result.success(MessageDetail(resp.summary, resp.bodyPlain, resp.bodyHtml, resp.attachments))
        } else {
            Result.failure(RuntimeException(resp.error))
        }
    }

    override fun fetchAttachment(accountId: String, folderId: String, uid: String, partId: String): Result<ByteArray> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val bytes = BurnMailJni.nativeFetchAttachment(clientHandle, accountId, folderId, uid, partId)
        return if (bytes != null) Result.success(bytes) else Result.failure(RuntimeException("Failed to fetch attachment"))
    }

    override fun setMessageFlags(
        accountId: String, folderId: String, uid: String, addFlags: Int, removeFlags: Int
    ): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OkResp>(
            BurnMailJni.nativeSetMessageFlags(clientHandle, accountId, folderId, uid, addFlags, removeFlags)
        )
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error))
    }

    override fun sendMessage(
        accountId: String,
        to: String,
        subject: String,
        bodyPlain: String,
        bodyHtml: String?,
        inReplyTo: String?,
        attachments: List<OutgoingAttachment>
    ): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val names = Array(attachments.size) { attachments[it].filename }
        val mimes = Array(attachments.size) { attachments[it].mimeType }
        val cids = Array(attachments.size) { attachments[it].contentId ?: "" }
        val inlines = BooleanArray(attachments.size) { attachments[it].isInline }
        val bytes = Array(attachments.size) { attachments[it].bytes }
        val raw = BurnMailJni.nativeSendMessage(
            clientHandle, accountId, to, subject, bodyPlain, bodyHtml ?: "", inReplyTo ?: "",
            names, mimes, cids, inlines, bytes
        )
        val resp = json.decodeFromString<OkResp>(raw)
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error))
    }

    override fun compileCompose(source: String, isTypst: Boolean, darkTheme: Boolean): Result<CompiledCompose> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<CompileResp>(BurnMailJni.nativeCompileCompose(source, isTypst, darkTheme))
        return if (resp.ok) {
            val assets = resp.inlineAssets.map { dto ->
                OutgoingAttachment(
                    filename = dto.filename,
                    mimeType = dto.mimeType,
                    contentId = dto.contentId,
                    isInline = true,
                    bytes = decodeBase64(dto.base64)
                )
            }
            Result.success(CompiledCompose(resp.html, resp.plainText, assets))
        } else {
            Result.failure(RuntimeException(resp.error))
        }
    }

    override fun htmlDocCreate(html: String, baseUrl: String?, imageSizes: Map<String, Pair<Float, Float>>): Long {
        if (!nativeReady) return 0L
        val entries = imageSizes.entries.toList()
        val srcs = Array(entries.size) { entries[it].key }
        val ws = FloatArray(entries.size) { entries[it].value.first }
        val hs = FloatArray(entries.size) { entries[it].value.second }
        return BurnMailJni.nativeHtmlDocCreate(html, baseUrl ?: "", srcs, ws, hs)
    }

    override fun htmlDocLayoutAndPaint(docHandle: Long, viewportWidth: Float): HtmlPaintResult {
        if (!nativeReady || docHandle == 0L) return HtmlPaintResult(ok = false, error = "Null doc")
        return json.decodeFromString(BurnMailJni.nativeHtmlDocLayoutAndPaint(docHandle, viewportWidth))
    }

    override fun htmlDocHitTestLink(docHandle: Long, x: Float, y: Float): String? =
        if (nativeReady && docHandle != 0L) BurnMailJni.nativeHtmlDocHitTestLink(docHandle, x, y) else null

    override fun htmlDocSelectRange(
        docHandle: Long,
        anchorX: Float,
        anchorY: Float,
        focusX: Float,
        focusY: Float
    ): HtmlTextSelection {
        if (!nativeReady || docHandle == 0L) return HtmlTextSelection()
        return json.decodeFromString(BurnMailJni.nativeHtmlDocSelectRange(docHandle, anchorX, anchorY, focusX, focusY))
    }

    override fun htmlDocSelectWord(docHandle: Long, x: Float, y: Float): HtmlTextSelection {
        if (!nativeReady || docHandle == 0L) return HtmlTextSelection()
        return json.decodeFromString(BurnMailJni.nativeHtmlDocSelectWord(docHandle, x, y))
    }

    override fun htmlDocSelectAll(docHandle: Long): HtmlTextSelection {
        if (!nativeReady || docHandle == 0L) return HtmlTextSelection()
        return json.decodeFromString(BurnMailJni.nativeHtmlDocSelectAll(docHandle))
    }

    override fun htmlDocDestroy(docHandle: Long) {
        if (nativeReady && docHandle != 0L) BurnMailJni.nativeHtmlDocDestroy(docHandle)
    }

    override fun httpFetchUrl(url: String, directProxy: Boolean, maxBytes: Int): ByteArray? =
        if (nativeReady) BurnMailJni.nativeHttpFetchUrl(url, directProxy, maxBytes) else null

    override fun oauthStartOutlook(directProxy: Boolean): Result<OAuthStartResult> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OAuthStartResp>(BurnMailJni.nativeOAuthStartOutlook(directProxy))
        return if (resp.ok) {
            Result.success(OAuthStartResult(resp.handle, resp.authUrl, resp.clientId, resp.tenant, resp.port))
        } else {
            Result.failure(RuntimeException(resp.error))
        }
    }

    override fun oauthFinish(handle: Long, timeoutMs: Int): Result<OAuthTokensResult> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OAuthFinishResp>(BurnMailJni.nativeOAuthFinish(handle, timeoutMs))
        return if (resp.ok) {
            Result.success(OAuthTokensResult(resp.accessToken, resp.refreshToken, resp.email, resp.displayName, resp.expiresAtMs))
        } else {
            Result.failure(RuntimeException(resp.error))
        }
    }

    override fun oauthCancel(handle: Long) {
        if (nativeReady && handle != 0L) BurnMailJni.nativeOAuthCancel(handle)
    }

    override fun watchFolderStart(accountId: String, folderId: String): Long {
        if (!nativeReady || clientHandle == 0L) return 0L
        return BurnMailJni.nativeWatchStart(clientHandle, accountId, folderId)
    }

    override fun watchFolderStop(watchHandle: Long) {
        if (nativeReady && watchHandle != 0L) BurnMailJni.nativeWatchStop(watchHandle)
    }

    override fun localDraftSave(draft: LocalDraftDetail): Result<String> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val names = Array(draft.attachments.size) { draft.attachments[it].filename }
        val mimes = Array(draft.attachments.size) { draft.attachments[it].mimeType }
        val bytes = Array(draft.attachments.size) { draft.attachments[it].bytes }
        val raw = BurnMailJni.nativeLocalDraftSave(
            clientHandle, draft.draftId, draft.accountId, draft.to, draft.subject,
            draft.body, draft.format, draft.inReplyTo, names, mimes, bytes
        )
        val resp = json.decodeFromString<DraftSaveResp>(raw)
        return if (resp.ok) Result.success(resp.draftId) else Result.failure(RuntimeException(resp.error.ifEmpty { "Failed to save draft" }))
    }

    override fun localDraftList(accountId: String): Result<List<LocalDraftSummary>> {
        if (!nativeReady || clientHandle == 0L) return Result.success(emptyList())
        val resp = json.decodeFromString<DraftListResp>(BurnMailJni.nativeLocalDraftList(clientHandle, accountId))
        return if (resp.ok) Result.success(resp.drafts) else Result.failure(RuntimeException(resp.error))
    }

    override fun localDraftGet(draftId: String): Result<LocalDraftDetail> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<DraftGetResp>(BurnMailJni.nativeLocalDraftGet(clientHandle, draftId))
        return if (resp.ok) {
            val atts = resp.attachments.map { DraftAttachment(it.filename, it.mimeType, decodeBase64(it.base64)) }
            Result.success(
                LocalDraftDetail(
                    draftId = resp.draftId,
                    accountId = resp.accountId,
                    to = resp.to,
                    subject = resp.subject,
                    body = resp.body,
                    format = resp.format,
                    inReplyTo = resp.inReplyTo,
                    updatedMs = resp.updatedMs,
                    attachments = atts
                )
            )
        } else {
            Result.failure(RuntimeException(resp.error.ifEmpty { "Draft not found" }))
        }
    }

    override fun localDraftDelete(draftId: String): Result<Unit> {
        if (!nativeReady || clientHandle == 0L) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<OkResp>(BurnMailJni.nativeLocalDraftDelete(clientHandle, draftId))
        return if (resp.ok) Result.success(Unit) else Result.failure(RuntimeException(resp.error))
    }

    override fun transferLanStart(payloadJson: String, ttlSeconds: Int): Result<LanPairingSession> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<TransferLanStartResp>(BurnMailJni.nativeTransferLanStart(payloadJson, ttlSeconds))
        return if (resp.ok && resp.handle != 0L) {
            Result.success(LanPairingSession(resp.handle, resp.pairUri))
        } else {
            Result.failure(RuntimeException(resp.error.ifEmpty { "Failed to start LAN pairing" }))
        }
    }

    override fun transferLanStatus(handle: Long): LanPairingStatus {
        if (!nativeReady || handle == 0L) return LanPairingStatus(LanTransferStates.STOPPED, 0)
        val packed = BurnMailJni.nativeTransferLanStatus(handle)
        val state = (packed ushr 32).toInt()
        val rem = (packed and 0xFFFFFFFFL).toInt()
        return LanPairingStatus(state, rem)
    }

    override fun transferLanStop(handle: Long) {
        if (nativeReady && handle != 0L) BurnMailJni.nativeTransferLanStop(handle)
    }

    override fun transferLanFetch(pairUri: String, timeoutMs: Int): Result<String> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<TransferPayloadResp>(BurnMailJni.nativeTransferLanFetch(pairUri, timeoutMs))
        return if (resp.ok) Result.success(resp.payload)
        else Result.failure(RuntimeException(resp.error.ifEmpty { "LAN pairing fetch failed" }))
    }

    override fun transferOfflineEncode(payloadJson: String, pin: String, maxChunkChars: Int): Result<List<String>> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<TransferPayloadResp>(
            BurnMailJni.nativeTransferOfflineEncode(payloadJson, pin, maxChunkChars)
        )
        return if (resp.ok) {
            val frames = resp.payload.lineSequence().map { it.trim() }.filter { it.isNotEmpty() }.toList()
            Result.success(frames)
        } else {
            Result.failure(RuntimeException(resp.error.ifEmpty { "Offline QR encode failed" }))
        }
    }

    override fun transferOfflineDecode(frames: List<String>, pin: String): Result<String> {
        if (!nativeReady) return Result.failure(IllegalStateException("Native core not ready"))
        val resp = json.decodeFromString<TransferPayloadResp>(
            BurnMailJni.nativeTransferOfflineDecode(frames.joinToString("\n"), pin)
        )
        return if (resp.ok) Result.success(resp.payload)
        else Result.failure(RuntimeException(resp.error.ifEmpty { "Offline QR decode failed" }))
    }
}
