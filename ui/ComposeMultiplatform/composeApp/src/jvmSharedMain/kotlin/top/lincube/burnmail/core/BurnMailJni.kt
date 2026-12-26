package top.lincube.burnmail.core

object BurnMailJni {
    @Volatile
    var tokenRefreshListener: ((String, String, String, Long) -> Unit)? = null

    @Volatile
    var watchEventListener: ((String, String, Int) -> Unit)? = null

    @JvmStatic
    fun onNativeTokenRefreshed(
        accountId: String,
        accessToken: String,
        refreshToken: String,
        expiresAtMs: Long
    ) {
        tokenRefreshListener?.invoke(accountId, accessToken, refreshToken, expiresAtMs)
    }

    @JvmStatic
    fun onNativeWatchEvent(
        accountId: String,
        folderId: String,
        eventKind: Int
    ) {
        watchEventListener?.invoke(accountId, folderId, eventKind)
    }

    @JvmStatic external fun nativeVersion(): String
    @JvmStatic external fun nativeClientCreate(dbPath: String, directProxy: Boolean): Long
    @JvmStatic external fun nativeClientDestroy(handle: Long)

    @JvmStatic external fun nativeAccountUpsert(
        handle: Long,
        accountId: String,
        email: String,
        displayName: String,
        provider: Int,
        authKind: Int,
        password: String,
        accessToken: String,
        refreshToken: String,
        tokenExpiresAtMs: Long,
        oauthClientId: String,
        oauthTenant: String,
        imapHost: String,
        imapPort: Int,
        smtpHost: String,
        smtpPort: Int
    ): String

    @JvmStatic external fun nativeAccountRemove(handle: Long, accountId: String): String
    @JvmStatic external fun nativeListFolders(handle: Long, accountId: String, refreshRemote: Boolean): String
    @JvmStatic external fun nativeSyncFolder(handle: Long, accountId: String, folderId: String, limit: Int): String
    @JvmStatic external fun nativeQueryMessages(
        handle: Long,
        unified: Boolean,
        accountId: String,
        folderId: String,
        search: String,
        limit: Int
    ): String

    @JvmStatic external fun nativeFetchMessage(
        handle: Long,
        accountId: String,
        folderId: String,
        uid: String
    ): String

    @JvmStatic external fun nativeFetchAttachment(
        handle: Long,
        accountId: String,
        folderId: String,
        uid: String,
        partId: String
    ): ByteArray?

    @JvmStatic external fun nativeSetMessageFlags(
        handle: Long,
        accountId: String,
        folderId: String,
        uid: String,
        addFlags: Int,
        removeFlags: Int
    ): String

    @JvmStatic external fun nativeSendMessage(
        handle: Long,
        accountId: String,
        to: String,
        subject: String,
        bodyPlain: String,
        bodyHtml: String,
        inReplyTo: String,
        attNames: Array<String>,
        attMimes: Array<String>,
        attCids: Array<String>,
        attInline: BooleanArray,
        attBytes: Array<ByteArray>
    ): String

    @JvmStatic external fun nativeCompileCompose(
        source: String,
        isTypst: Boolean,
        darkTheme: Boolean
    ): String

    @JvmStatic external fun nativeHtmlDocCreate(
        html: String,
        baseUrl: String,
        imgSrcs: Array<String>,
        imgWs: FloatArray,
        imgHs: FloatArray
    ): Long

    @JvmStatic external fun nativeHtmlDocLayoutAndPaint(docHandle: Long, viewportWidth: Float): String
    @JvmStatic external fun nativeHtmlDocHitTestLink(docHandle: Long, x: Float, y: Float): String?
    @JvmStatic external fun nativeHtmlDocSelectRange(
        docHandle: Long,
        anchorX: Float,
        anchorY: Float,
        focusX: Float,
        focusY: Float
    ): String
    @JvmStatic external fun nativeHtmlDocSelectWord(docHandle: Long, x: Float, y: Float): String
    @JvmStatic external fun nativeHtmlDocSelectAll(docHandle: Long): String
    @JvmStatic external fun nativeHtmlDocDestroy(docHandle: Long)

    @JvmStatic external fun nativeHttpFetchUrl(url: String, directProxy: Boolean, maxBytes: Int): ByteArray?

    @JvmStatic external fun nativeOAuthStartOutlook(directProxy: Boolean): String
    @JvmStatic external fun nativeOAuthFinish(handle: Long, timeoutMs: Int): String
    @JvmStatic external fun nativeOAuthCancel(handle: Long)

    @JvmStatic external fun nativeWatchStart(handle: Long, accountId: String, folderId: String): Long
    @JvmStatic external fun nativeWatchStop(watchHandle: Long)

    @JvmStatic external fun nativePickFiles(title: String): Array<String>
    @JvmStatic external fun nativeSaveFile(title: String, suggestedName: String): String?

    @JvmStatic external fun nativeLocalDraftSave(
        handle: Long,
        draftId: String,
        accountId: String,
        to: String,
        subject: String,
        body: String,
        format: String,
        inReplyTo: String,
        attNames: Array<String>,
        attMimes: Array<String>,
        attBytes: Array<ByteArray>
    ): String

    @JvmStatic external fun nativeLocalDraftList(handle: Long, accountId: String): String
    @JvmStatic external fun nativeLocalDraftGet(handle: Long, draftId: String): String
    @JvmStatic external fun nativeLocalDraftDelete(handle: Long, draftId: String): String

    @JvmStatic external fun nativeTransferLanStart(payloadJson: String, ttlSeconds: Int): String
    @JvmStatic external fun nativeTransferLanStatus(handle: Long): Long
    @JvmStatic external fun nativeTransferLanStop(handle: Long)
    @JvmStatic external fun nativeTransferLanFetch(pairUri: String, timeoutMs: Int): String
    @JvmStatic external fun nativeTransferOfflineEncode(payloadJson: String, pin: String, maxChunkChars: Int): String
    @JvmStatic external fun nativeTransferOfflineDecode(framesNewline: String, pin: String): String
}
