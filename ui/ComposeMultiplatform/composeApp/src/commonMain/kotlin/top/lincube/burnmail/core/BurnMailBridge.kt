package top.lincube.burnmail.core

object WatchEvents {
    const val NEW_MAIL = 0
    const val FLAGS_CHANGED = 1
    const val DISCONNECTED = 2
}

interface BurnMailBridge {
    var onTokenRefreshed: ((accountId: String, accessToken: String, refreshToken: String, expiresAtMs: Long) -> Unit)?
    var onWatchEvent: ((accountId: String, folderId: String, eventKind: Int) -> Unit)?

    fun version(): String
    fun isNativeAvailable(): Boolean
    fun openClient(dbPath: String, directProxy: Boolean): Boolean
    fun closeClient()

    fun accountUpsert(acc: SavedAccount): Result<Unit>
    fun accountRemove(accountId: String): Result<Unit>
    fun listFolders(accountId: String, refreshRemote: Boolean): Result<List<FolderInfo>>
    fun syncFolder(accountId: String, folderId: String, limit: Int = 50): Result<Unit>
    fun queryMessages(
        unified: Boolean,
        accountId: String,
        folderId: String,
        search: String = "",
        limit: Int = 150
    ): Result<List<MessageSummary>>

    fun fetchMessage(accountId: String, folderId: String, uid: String): Result<MessageDetail>
    fun fetchAttachment(accountId: String, folderId: String, uid: String, partId: String): Result<ByteArray>
    fun setMessageFlags(
        accountId: String,
        folderId: String,
        uid: String,
        addFlags: Int,
        removeFlags: Int
    ): Result<Unit>

    fun sendMessage(
        accountId: String,
        to: String,
        subject: String,
        bodyPlain: String,
        bodyHtml: String?,
        inReplyTo: String?,
        attachments: List<OutgoingAttachment>
    ): Result<Unit>

    fun compileCompose(source: String, isTypst: Boolean, darkTheme: Boolean): Result<CompiledCompose>

    fun htmlDocCreate(html: String, baseUrl: String?, imageSizes: Map<String, Pair<Float, Float>>): Long
    fun htmlDocLayoutAndPaint(docHandle: Long, viewportWidth: Float): HtmlPaintResult
    fun htmlDocHitTestLink(docHandle: Long, x: Float, y: Float): String?
    fun htmlDocDestroy(docHandle: Long)

    fun httpFetchUrl(url: String, directProxy: Boolean, maxBytes: Int = 8 * 1024 * 1024): ByteArray?

    fun oauthStartOutlook(directProxy: Boolean): Result<OAuthStartResult>
    fun oauthFinish(handle: Long, timeoutMs: Int = 180_000): Result<OAuthTokensResult>
    fun oauthCancel(handle: Long)

    fun watchFolderStart(accountId: String, folderId: String): Long
    fun watchFolderStop(watchHandle: Long)

    fun localDraftSave(draft: LocalDraftDetail): Result<String>
    fun localDraftList(accountId: String = ""): Result<List<LocalDraftSummary>>
    fun localDraftGet(draftId: String): Result<LocalDraftDetail>
    fun localDraftDelete(draftId: String): Result<Unit>
}
