@file:OptIn(ExperimentalForeignApi::class)

package top.lincube.burnmail.core

import kotlinx.cinterop.*
import top.lincube.burnmail.cinterop.*

private fun iosWatchCallback(
    accountId: CPointer<ByteVar>?,
    folderId: CPointer<ByteVar>?,
    eventKind: bm_watch_event_kind_t,
    userData: COpaquePointer?
) {
    val acc = accountId?.toKString() ?: return
    val fld = folderId?.toKString() ?: return
    val bridge = userData?.asStableRef<IosBurnMailBridge>()?.get() ?: return
    bridge.onWatchEvent?.invoke(acc, fld, eventKind.toInt())
}

class IosBurnMailBridge : BurnMailBridge {
    private var client: CPointer<bm_client_t>? = null
    private val watchRefs = HashMap<Long, StableRef<IosBurnMailBridge>>()

    override var onTokenRefreshed: ((String, String, String, Long) -> Unit)? = null
    override var onWatchEvent: ((String, String, Int) -> Unit)? = null

    init {
        bm_global_init()
    }

    override fun isNativeAvailable(): Boolean = true

    override fun version(): String = bm_version_string()?.toKString() ?: "0.1.0"

    override fun openClient(dbPath: String, directProxy: Boolean): Boolean = memScoped {
        closeClient()
        val opts = alloc<bm_client_options_t>()
        opts.struct_size = sizeOf<bm_client_options_t>().convert()
        opts.db_path = dbPath.cstr.ptr
        opts.proxy.mode = if (directProxy) BM_PROXY_DIRECT else BM_PROXY_SYSTEM
        val outClient = alloc<CPointerVar<bm_client_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_client_create(opts.ptr, outClient.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        if (st == BM_OK && outClient.value != null) {
            client = outClient.value
            true
        } else {
            false
        }
    }

    override fun closeClient() {
        client?.let { bm_client_destroy(it) }
        client = null
    }

    override fun accountUpsert(acc: SavedAccount): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val cfg = alloc<bm_account_config_t>()
        cfg.struct_size = sizeOf<bm_account_config_t>().convert()
        cfg.account_id = acc.accountId.cstr.ptr
        cfg.email = acc.email.cstr.ptr
        cfg.display_name = (acc.displayName.ifEmpty { acc.email }).cstr.ptr
        cfg.provider = acc.provider.convert()
        cfg.auth_kind = acc.authKind.convert()
        if (acc.password.isNotEmpty()) cfg.password = acc.password.cstr.ptr
        if (acc.accessToken.isNotEmpty()) cfg.access_token = acc.accessToken.cstr.ptr
        if (acc.refreshToken.isNotEmpty()) cfg.refresh_token = acc.refreshToken.cstr.ptr
        cfg.token_expires_at_ms = acc.tokenExpiresAtMs
        if (acc.authKind == AuthKinds.OAUTH2_XOAUTH2 && acc.oauthClientId.isNotEmpty()) {
            val oc = alloc<bm_oauth_config_t>()
            oc.struct_size = sizeOf<bm_oauth_config_t>().convert()
            oc.provider = if (acc.provider == ProviderKinds.GMAIL) BM_OAUTH_GMAIL else BM_OAUTH_OUTLOOK
            oc.client_id = acc.oauthClientId.cstr.ptr
            oc.tenant = acc.oauthTenant.ifEmpty { "consumers" }.cstr.ptr
            cfg.oauth = oc.ptr
        }
        if (acc.imapHost.isNotEmpty()) {
            cfg.imap.host = acc.imapHost.cstr.ptr
            cfg.imap.port = acc.imapPort.toUShort()
            cfg.imap.security = if (acc.imapPort == 143) BM_SECURITY_STARTTLS else BM_SECURITY_IMPLICIT_TLS
        }
        if (acc.smtpHost.isNotEmpty()) {
            cfg.smtp.host = acc.smtpHost.cstr.ptr
            cfg.smtp.port = acc.smtpPort.toUShort()
            cfg.smtp.security = if (acc.smtpPort == 587) BM_SECURITY_STARTTLS else BM_SECURITY_IMPLICIT_TLS
        }
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_account_upsert(cli, cfg.ptr, outErr.ptr)
        val msg = outErr.value?.pointed?.message?.toKString() ?: "Account upsert failed"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(msg))
    }

    override fun accountRemove(accountId: String): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_account_remove(cli, accountId, outErr.ptr)
        val msg = outErr.value?.pointed?.message?.toKString() ?: "Account remove failed"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(msg))
    }

    override fun listFolders(accountId: String, refreshRemote: Boolean): Result<List<FolderInfo>> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outList = alloc<CPointerVar<bm_folder_list_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_list_folders(cli, accountId, refreshRemote, null, outList.ptr, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "List folders failed"
        bm_error_free(outErr.value)
        val list = outList.value
        if (st != BM_OK || list == null) {
            if (list != null) bm_folder_list_free(list)
            return Result.failure(RuntimeException(errMsg))
        }
        val res = ArrayList<FolderInfo>()
        val items = list.pointed.items
        val count = list.pointed.count.toInt()
        if (items != null) {
            for (i in 0 until count) {
                val f = items[i]
                val fid = f.folder_id?.toKString() ?: ""
                res.add(FolderInfo(fid, f.display_name?.toKString() ?: fid, f.role.toInt(), f.unread_count.toInt()))
            }
        }
        bm_folder_list_free(list)
        Result.success(res)
    }

    override fun syncFolder(accountId: String, folderId: String, limit: Int): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_sync_folder(cli, accountId, folderId, limit.toUInt(), null, null, null, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Sync failed"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(errMsg))
    }

    override fun queryMessages(
        unified: Boolean, accountId: String, folderId: String, search: String, limit: Int
    ): Result<List<MessageSummary>> = memScoped {
        val cli = client ?: return Result.success(emptyList())
        val outList = alloc<CPointerVar<bm_message_summary_list_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val q = search.ifEmpty { null }
        val st = if (unified) {
            bm_query_unified_messages(cli, BM_FOLDER_INBOX, q, 0u, limit.toUInt(), outList.ptr, outErr.ptr)
        } else {
            bm_query_messages(cli, accountId, folderId, q, 0u, limit.toUInt(), outList.ptr, outErr.ptr)
        }
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Query failed"
        bm_error_free(outErr.value)
        val list = outList.value
        if (st != BM_OK || list == null) {
            if (list != null) bm_message_summary_list_free(list)
            return Result.failure(RuntimeException(errMsg))
        }
        val res = ArrayList<MessageSummary>()
        val items = list.pointed.items
        val count = list.pointed.count.toInt()
        if (items != null) {
            for (i in 0 until count) {
                val m = items[i]
                res.add(
                    MessageSummary(
                        accountId = m.account_id?.toKString() ?: accountId,
                        folderId = m.folder_id?.toKString() ?: folderId,
                        uid = m.message_uid?.toKString() ?: "",
                        messageId = m.message_id?.toKString() ?: "",
                        fromName = m.from.display_name?.toKString()?.ifEmpty { null } ?: (m.from.email?.toKString() ?: ""),
                        fromEmail = m.from.email?.toKString() ?: "",
                        subject = m.subject?.toKString() ?: "",
                        snippet = m.snippet?.toKString() ?: "",
                        dateMs = m.date_ms,
                        flags = m.flags.toInt(),
                        hasAttachments = m.has_attachments
                    )
                )
            }
        }
        bm_message_summary_list_free(list)
        Result.success(res)
    }

    override fun fetchMessage(accountId: String, folderId: String, uid: String): Result<MessageDetail> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outDetail = alloc<CPointerVar<bm_message_detail_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_fetch_message(cli, accountId, folderId, uid, null, outDetail.ptr, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Fetch failed"
        bm_error_free(outErr.value)
        val det = outDetail.value
        if (st != BM_OK || det == null) {
            if (det != null) bm_message_detail_free(det)
            return Result.failure(RuntimeException(errMsg))
        }
        val s = det.pointed.summary
        val summary = MessageSummary(
            accountId = s.account_id?.toKString() ?: accountId,
            folderId = s.folder_id?.toKString() ?: folderId,
            uid = s.message_uid?.toKString() ?: uid,
            messageId = s.message_id?.toKString() ?: "",
            fromName = s.from.display_name?.toKString()?.ifEmpty { null } ?: (s.from.email?.toKString() ?: ""),
            fromEmail = s.from.email?.toKString() ?: "",
            subject = s.subject?.toKString() ?: "",
            snippet = s.snippet?.toKString() ?: "",
            dateMs = s.date_ms,
            flags = s.flags.toInt(),
            hasAttachments = s.has_attachments
        )
        val atts = ArrayList<AttachmentMeta>()
        val attPtr = det.pointed.attachments
        val attCnt = det.pointed.attachment_count.toInt()
        if (attPtr != null) {
            for (i in 0 until attCnt) {
                val a = attPtr[i]
                atts.add(
                    AttachmentMeta(
                        partId = a.part_id?.toKString() ?: "",
                        filename = a.filename?.toKString() ?: "",
                        mimeType = a.mime_type?.toKString() ?: "application/octet-stream",
                        contentId = a.content_id?.toKString() ?: "",
                        sizeBytes = a.size_bytes.toLong(),
                        isInline = a.is_inline
                    )
                )
            }
        }
        val plain = det.pointed.body_plain?.toKString() ?: ""
        val html = det.pointed.body_html?.toKString() ?: ""
        bm_message_detail_free(det)
        Result.success(MessageDetail(summary, plain, html, atts))
    }

    override fun fetchAttachment(accountId: String, folderId: String, uid: String, partId: String): Result<ByteArray> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outBytes = alloc<CPointerVar<UByteVar>>()
        val outLen = alloc<platform.posix.size_tVar>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_fetch_attachment(cli, accountId, folderId, uid, partId, null, outBytes.ptr, outLen.ptr, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Attachment download failed"
        bm_error_free(outErr.value)
        val ptr = outBytes.value
        val len = outLen.value.toInt()
        if (st != BM_OK) {
            if (ptr != null) bm_bytes_free(ptr)
            return Result.failure(RuntimeException(errMsg))
        }
        val arr = if (ptr != null && len > 0) ptr.readBytes(len) else ByteArray(0)
        if (ptr != null) bm_bytes_free(ptr)
        Result.success(arr)
    }

    override fun setMessageFlags(
        accountId: String, folderId: String, uid: String, addFlags: Int, removeFlags: Int
    ): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val uids = allocArray<CPointerVar<ByteVar>>(1)
        uids[0] = uid.cstr.ptr
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_set_message_flags(cli, accountId, folderId, uids, 1u, addFlags.toUInt(), removeFlags.toUInt(), null, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Flag update failed"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(errMsg))
    }

    override fun sendMessage(
        accountId: String, to: String, subject: String, bodyPlain: String,
        bodyHtml: String?, inReplyTo: String?, attachments: List<OutgoingAttachment>
    ): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val toAddr = alloc<bm_address_t>()
        toAddr.email = to.cstr.ptr
        val draft = alloc<bm_draft_t>()
        draft.struct_size = sizeOf<bm_draft_t>().convert()
        draft.to = toAddr.ptr
        draft.to_count = 1u
        draft.subject = subject.cstr.ptr
        draft.body_plain = bodyPlain.cstr.ptr
        if (!bodyHtml.isNullOrEmpty()) draft.body_html = bodyHtml.cstr.ptr
        if (!inReplyTo.isNullOrEmpty()) {
            draft.in_reply_to = inReplyTo.cstr.ptr
            draft.references = inReplyTo.cstr.ptr
        }
        if (attachments.isNotEmpty()) {
            val arr = allocArray<bm_attachment_input_t>(attachments.size)
            for (i in attachments.indices) {
                val a = attachments[i]
                arr[i].filename = a.filename.cstr.ptr
                arr[i].mime_type = a.mimeType.cstr.ptr
                arr[i].is_inline = a.isInline
                if (!a.contentId.isNullOrEmpty()) arr[i].content_id = a.contentId.cstr.ptr
                if (a.bytes.isNotEmpty()) {
                    val buf = allocArray<UByteVar>(a.bytes.size)
                    for (j in a.bytes.indices) buf[j] = a.bytes[j].toUByte()
                    arr[i].data = buf
                    arr[i].data_len = a.bytes.size.convert()
                }
            }
            draft.attachments = arr
            draft.attachment_count = attachments.size.convert()
        }
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_send_message(cli, accountId, draft.ptr, null, outErr.ptr)
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Send failed"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(errMsg))
    }

    override fun compileCompose(source: String, isTypst: Boolean, darkTheme: Boolean): Result<CompiledCompose> = memScoped {
        val outRes = alloc<CPointerVar<bm_compiled_markdown_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val bytes = source.encodeToByteArray()
        val st = if (isTypst) {
            val topts = alloc<bm_typst_options_t>()
            topts.struct_size = sizeOf<bm_typst_options_t>().convert()
            topts.flags = (BM_TYPST_DEFAULT or (if (darkTheme) BM_TYPST_DARK_THEME else 0u)).convert()
            bm_typst_compile(source, bytes.size.convert(), topts.ptr, outRes.ptr, outErr.ptr)
        } else {
            val mopts = alloc<bm_markdown_options_t>()
            mopts.struct_size = sizeOf<bm_markdown_options_t>().convert()
            mopts.flags = (BM_MD_GFM or BM_MD_LATEX_MATH or BM_MD_GITHUB_ALERTS or (if (darkTheme) BM_MD_DARK_THEME else 0u)).convert()
            bm_markdown_compile(source, bytes.size.convert(), mopts.ptr, outRes.ptr, outErr.ptr)
        }
        val errMsg = outErr.value?.pointed?.message?.toKString() ?: "Compile failed"
        bm_error_free(outErr.value)
        val res = outRes.value
        if (st != BM_OK || res == null) {
            if (res != null) bm_compiled_markdown_free(res)
            return Result.failure(RuntimeException(errMsg))
        }
        val html = res.pointed.html?.toKString() ?: ""
        val plain = res.pointed.plain_text?.toKString() ?: source
        val assets = ArrayList<OutgoingAttachment>()
        val ptr = res.pointed.inline_assets
        val cnt = res.pointed.inline_asset_count.toInt()
        if (ptr != null) {
            for (i in 0 until cnt) {
                val a = ptr[i]
                val data = if (a.data != null && a.data_len > 0u) a.data!!.readBytes(a.data_len.toInt()) else ByteArray(0)
                assets.add(
                    OutgoingAttachment(
                        filename = a.filename?.toKString() ?: "asset.png",
                        mimeType = a.mime_type?.toKString() ?: "image/png",
                        contentId = a.content_id?.toKString(),
                        isInline = true,
                        bytes = data
                    )
                )
            }
        }
        bm_compiled_markdown_free(res)
        Result.success(CompiledCompose(html, plain, assets))
    }

    override fun htmlDocCreate(html: String, baseUrl: String?, imageSizes: Map<String, Pair<Float, Float>>): Long = memScoped {
        val outDoc = alloc<CPointerVar<bm_html_doc_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_html_doc_create(html, baseUrl, null, outDoc.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        if (st == BM_OK && outDoc.value != null) outDoc.value.rawValue.toLong() else 0L
    }

    override fun htmlDocLayoutAndPaint(docHandle: Long, viewportWidth: Float): HtmlPaintResult = memScoped {
        if (docHandle == 0L) return HtmlPaintResult(ok = false, error = "Null doc")
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return HtmlPaintResult(ok = false)
        val cw = alloc<FloatVar>()
        val ch = alloc<FloatVar>()
        bm_html_doc_layout(doc, viewportWidth.coerceAtLeast(120f), cw.ptr, ch.ptr)
        val outList = alloc<CPointerVar<bm_draw_list_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_html_doc_paint(doc, 0f, 0f, null, outList.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        val dl = outList.value
        if (st != BM_OK || dl == null) {
            if (dl != null) bm_draw_list_free(dl)
            return HtmlPaintResult(ok = false, error = "Paint failed")
        }
        val cmds = ArrayList<DrawCmd>()
        val arr = dl.pointed.commands
        val cnt = dl.pointed.count.toInt()
        if (arr != null) {
            for (i in 0 until cnt) {
                val c = arr[i]
                val col = ((c.color.a.toLong() and 0xFFL) shl 24) or
                    ((c.color.r.toLong() and 0xFFL) shl 16) or
                    ((c.color.g.toLong() and 0xFFL) shl 8) or
                    (c.color.b.toLong() and 0xFFL)
                cmds.add(
                    DrawCmd(
                        kind = c.kind.toInt(),
                        x = c.rect.x,
                        y = c.rect.y,
                        w = c.rect.width,
                        h = c.rect.height,
                        color = col,
                        r = c.radius.top_left_x,
                        sw = maxOf(c.borders.top.width, c.borders.left.width, c.borders.bottom.width, c.borders.right.width),
                        text = c.text?.toKString() ?: "",
                        src = c.src?.toKString() ?: ""
                    )
                )
            }
        }
        bm_draw_list_free(dl)
        HtmlPaintResult(ok = true, width = cw.value, height = ch.value, commands = cmds)
    }

    override fun htmlDocHitTestLink(docHandle: Long, x: Float, y: Float): String? {
        if (docHandle == 0L) return null
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return null
        val url = bm_html_doc_hit_test_link(doc, x, y) ?: return null
        val str = url.toKString()
        bm_string_free(url)
        return str
    }

    private fun readAndFreeSelection(sel: CPointer<bm_text_selection_t>?): HtmlTextSelection {
        if (sel == null) return HtmlTextSelection()
        val text = sel.pointed.selected_text?.toKString() ?: ""
        val rects = ArrayList<TextSelectionRect>()
        val ptr = sel.pointed.rects
        val cnt = sel.pointed.rect_count.toInt()
        if (ptr != null) {
            for (i in 0 until cnt) {
                val r = ptr[i]
                rects.add(TextSelectionRect(r.x, r.y, r.width, r.height))
            }
        }
        bm_text_selection_free(sel)
        return HtmlTextSelection(ok = true, text = text, rects = rects)
    }

    override fun htmlDocSelectRange(
        docHandle: Long,
        anchorX: Float,
        anchorY: Float,
        focusX: Float,
        focusY: Float
    ): HtmlTextSelection = memScoped {
        if (docHandle == 0L) return HtmlTextSelection()
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return HtmlTextSelection()
        val outSel = alloc<CPointerVar<bm_text_selection_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        bm_html_doc_select_range(doc, anchorX, anchorY, focusX, focusY, outSel.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        readAndFreeSelection(outSel.value)
    }

    override fun htmlDocSelectWord(docHandle: Long, x: Float, y: Float): HtmlTextSelection = memScoped {
        if (docHandle == 0L) return HtmlTextSelection()
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return HtmlTextSelection()
        val outSel = alloc<CPointerVar<bm_text_selection_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        bm_html_doc_select_word(doc, x, y, outSel.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        readAndFreeSelection(outSel.value)
    }

    override fun htmlDocSelectAll(docHandle: Long): HtmlTextSelection = memScoped {
        if (docHandle == 0L) return HtmlTextSelection()
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return HtmlTextSelection()
        val outSel = alloc<CPointerVar<bm_text_selection_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        bm_html_doc_select_all(doc, outSel.ptr, outErr.ptr)
        bm_error_free(outErr.value)
        readAndFreeSelection(outSel.value)
    }

    override fun htmlDocDestroy(docHandle: Long) {
        if (docHandle == 0L) return
        val doc: CPointer<bm_html_doc_t> = interpretCPointer(nativeNullPtr + docHandle) ?: return
        bm_html_doc_destroy(doc)
    }

    override fun httpFetchUrl(url: String, directProxy: Boolean, maxBytes: Int): ByteArray? = memScoped {
        val proxy = alloc<bm_proxy_config_t>()
        proxy.mode = if (directProxy) BM_PROXY_DIRECT else BM_PROXY_SYSTEM
        val outBytes = alloc<CPointerVar<UByteVar>>()
        val outLen = alloc<platform.posix.size_tVar>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_http_fetch_url(url, proxy.ptr, maxBytes.toUInt(), 12000u, null, outBytes.ptr, outLen.ptr, null, outErr.ptr)
        bm_error_free(outErr.value)
        val ptr = outBytes.value
        val len = outLen.value.toInt()
        if (st != BM_OK || ptr == null || len <= 0) {
            if (ptr != null) bm_bytes_free(ptr)
            return null
        }
        val arr = ptr.readBytes(len)
        bm_bytes_free(ptr)
        arr
    }

    override fun oauthStartOutlook(directProxy: Boolean): Result<OAuthStartResult> = memScoped {
        val outCid = alloc<CPointerVar<ByteVar>>()
        val outTenant = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st1 = bm_oauth_resolve_client_id(BM_OAUTH_OUTLOOK, outCid.ptr, outTenant.ptr, outErr.ptr)
        if (st1 != BM_OK || outCid.value == null) {
            val em = outErr.value?.pointed?.message?.toKString() ?: "Outlook client_id missing"
            bm_error_free(outErr.value)
            bm_string_free(outCid.value)
            bm_string_free(outTenant.value)
            return Result.failure(RuntimeException(em))
        }
        val cid = outCid.value!!.toKString()
        val tenant = outTenant.value?.toKString()?.ifEmpty { "consumers" } ?: "consumers"
        bm_string_free(outCid.value)
        bm_string_free(outTenant.value)
        bm_error_free(outErr.value)
        outErr.value = null

        val cfg = alloc<bm_oauth_config_t>()
        cfg.struct_size = sizeOf<bm_oauth_config_t>().convert()
        cfg.provider = BM_OAUTH_OUTLOOK
        cfg.client_id = cid.cstr.ptr
        cfg.tenant = tenant.cstr.ptr
        cfg.proxy.mode = if (directProxy) BM_PROXY_DIRECT else BM_PROXY_SYSTEM

        val outLb = alloc<CPointerVar<bm_oauth_loopback_t>>()
        val outUrl = alloc<CPointerVar<ByteVar>>()
        val st2 = bm_oauth_loopback_start(cfg.ptr, 0u, outLb.ptr, outUrl.ptr, outErr.ptr)
        val em2 = outErr.value?.pointed?.message?.toKString() ?: "Loopback start failed"
        bm_error_free(outErr.value)
        if (st2 != BM_OK || outLb.value == null || outUrl.value == null) {
            bm_oauth_loopback_free(outLb.value)
            bm_string_free(outUrl.value)
            return Result.failure(RuntimeException(em2))
        }
        val url = outUrl.value!!.toKString()
        val port = bm_oauth_loopback_port(outLb.value).toInt()
        bm_string_free(outUrl.value)
        Result.success(OAuthStartResult(outLb.value.rawValue.toLong(), url, cid, tenant, port))
    }

    override fun oauthFinish(handle: Long, timeoutMs: Int): Result<OAuthTokensResult> = memScoped {
        if (handle == 0L) return Result.failure(IllegalArgumentException("Invalid loopback handle"))
        val lb: CPointer<bm_oauth_loopback_t> = interpretCPointer(nativeNullPtr + handle)
            ?: return Result.failure(IllegalArgumentException("Null loopback handle"))
        val outTok = alloc<CPointerVar<bm_oauth_tokens_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_oauth_loopback_finish(lb, timeoutMs.toUInt(), null, outTok.ptr, outErr.ptr)
        bm_oauth_loopback_free(lb)
        val em = outErr.value?.pointed?.message?.toKString() ?: "OAuth failed"
        bm_error_free(outErr.value)
        val tok = outTok.value
        if (st != BM_OK || tok == null) {
            if (tok != null) bm_oauth_tokens_free(tok)
            return Result.failure(RuntimeException(em))
        }
        val res = OAuthTokensResult(
            accessToken = tok.pointed.access_token?.toKString() ?: "",
            refreshToken = tok.pointed.refresh_token?.toKString() ?: "",
            email = tok.pointed.account_email?.toKString() ?: "",
            displayName = tok.pointed.account_name?.toKString() ?: "",
            expiresAtMs = tok.pointed.expires_at_ms
        )
        bm_oauth_tokens_free(tok)
        Result.success(res)
    }

    override fun oauthCancel(handle: Long) {
        if (handle == 0L) return
        val lb: CPointer<bm_oauth_loopback_t> = interpretCPointer(nativeNullPtr + handle) ?: return
        bm_oauth_loopback_cancel(lb)
    }

    override fun watchFolderStart(accountId: String, folderId: String): Long = memScoped {
        val cli = client ?: return 0L
        val ref = StableRef.create(this@IosBurnMailBridge)
        val outWatch = alloc<CPointerVar<bm_watch_handle_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_folder_watch_start(
            cli,
            accountId.cstr.ptr,
            folderId.cstr.ptr,
            staticCFunction(::iosWatchCallback),
            ref.asCPointer(),
            outWatch.ptr,
            outErr.ptr
        )
        bm_error_free(outErr.value)
        val wh = outWatch.value
        if (st != BM_OK || wh == null) {
            ref.dispose()
            return 0L
        }
        val key = wh.rawValue.toLong()
        watchRefs[key] = ref
        key
    }

    override fun watchFolderStop(watchHandle: Long) {
        if (watchHandle == 0L) return
        val wh: CPointer<bm_watch_handle_t>? = interpretCPointer(nativeNullPtr + watchHandle)
        if (wh != null) bm_folder_watch_stop(wh)
        watchRefs.remove(watchHandle)?.dispose()
    }

    override fun localDraftSave(draft: LocalDraftDetail): Result<String> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val cd = alloc<bm_local_draft_t>()
        if (draft.draftId.isNotEmpty()) cd.draft_id = draft.draftId.cstr.ptr
        if (draft.accountId.isNotEmpty()) cd.account_id = draft.accountId.cstr.ptr
        cd.to = draft.to.cstr.ptr
        cd.subject = draft.subject.cstr.ptr
        cd.body = draft.body.cstr.ptr
        cd.format = draft.format.ifEmpty { "markdown" }.cstr.ptr
        cd.in_reply_to = draft.inReplyTo.cstr.ptr
        if (draft.attachments.isNotEmpty()) {
            val arr = allocArray<bm_local_draft_attachment_t>(draft.attachments.size)
            draft.attachments.forEachIndexed { idx, a ->
                arr[idx].filename = a.filename.cstr.ptr
                arr[idx].mime_type = a.mimeType.cstr.ptr
                arr[idx].data_len = a.bytes.size.convert()
                if (a.bytes.isNotEmpty()) {
                    val buf = allocArray<UByteVar>(a.bytes.size)
                    a.bytes.forEachIndexed { bi, bv -> buf[bi] = bv.toUByte() }
                    arr[idx].data = buf
                }
            }
            cd.attachments = arr
            cd.attachment_count = draft.attachments.size.convert()
        }
        val outId = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_local_draft_save(cli, cd.ptr, outId.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Failed to save draft"
        bm_error_free(outErr.value)
        if (st != BM_OK) return Result.failure(RuntimeException(em))
        val id = outId.value?.toKString() ?: ""
        bm_string_free(outId.value)
        Result.success(id)
    }

    override fun localDraftList(accountId: String): Result<List<LocalDraftSummary>> = memScoped {
        val cli = client ?: return Result.success(emptyList())
        val outList = alloc<CPointerVar<bm_local_draft_list_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_local_draft_list(cli, accountId.ifEmpty { null }, outList.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Failed to list drafts"
        bm_error_free(outErr.value)
        val list = outList.value
        if (st != BM_OK || list == null) {
            if (list != null) bm_local_draft_list_free(list)
            return Result.failure(RuntimeException(em))
        }
        val out = ArrayList<LocalDraftSummary>()
        val items = list.pointed.items
        val n = list.pointed.count.toInt()
        if (items != null) {
            for (i in 0 until n) {
                val d = items[i]
                out.add(
                    LocalDraftSummary(
                        draftId = d.draft_id?.toKString() ?: "",
                        accountId = d.account_id?.toKString() ?: "",
                        to = d.to?.toKString() ?: "",
                        subject = d.subject?.toKString() ?: "",
                        body = d.body?.toKString() ?: "",
                        format = d.format?.toKString() ?: "markdown",
                        inReplyTo = d.in_reply_to?.toKString() ?: "",
                        updatedMs = d.updated_ms,
                        attachmentCount = d.attachment_count.toInt()
                    )
                )
            }
        }
        bm_local_draft_list_free(list)
        Result.success(out)
    }

    override fun localDraftGet(draftId: String): Result<LocalDraftDetail> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outDraft = alloc<CPointerVar<bm_local_draft_t>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_local_draft_get(cli, draftId, outDraft.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Draft not found"
        bm_error_free(outErr.value)
        val d = outDraft.value
        if (st != BM_OK || d == null) {
            if (d != null) bm_local_draft_free(d)
            return Result.failure(RuntimeException(em))
        }
        val atts = ArrayList<DraftAttachment>()
        val arr = d.pointed.attachments
        val cnt = d.pointed.attachment_count.toInt()
        if (arr != null) {
            for (i in 0 until cnt) {
                val a = arr[i]
                val len = a.data_len.toInt()
                val bytes = ByteArray(len)
                val ptr = a.data
                if (ptr != null && len > 0) {
                    for (bi in 0 until len) bytes[bi] = ptr[bi].toByte()
                }
                atts.add(
                    DraftAttachment(
                        a.filename?.toKString() ?: "attachment.bin",
                        a.mime_type?.toKString() ?: "application/octet-stream",
                        bytes
                    )
                )
            }
        }
        val res = LocalDraftDetail(
            draftId = d.pointed.draft_id?.toKString() ?: "",
            accountId = d.pointed.account_id?.toKString() ?: "",
            to = d.pointed.to?.toKString() ?: "",
            subject = d.pointed.subject?.toKString() ?: "",
            body = d.pointed.body?.toKString() ?: "",
            format = d.pointed.format?.toKString() ?: "markdown",
            inReplyTo = d.pointed.in_reply_to?.toKString() ?: "",
            updatedMs = d.pointed.updated_ms,
            attachments = atts
        )
        bm_local_draft_free(d)
        Result.success(res)
    }

    override fun localDraftDelete(draftId: String): Result<Unit> = memScoped {
        val cli = client ?: return Result.failure(IllegalStateException("Client not open"))
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_local_draft_delete(cli, draftId, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Failed to delete draft"
        bm_error_free(outErr.value)
        if (st == BM_OK) Result.success(Unit) else Result.failure(RuntimeException(em))
    }

    override fun transferLanStart(payloadJson: String, ttlSeconds: Int): Result<LanPairingSession> = memScoped {
        val outH = alloc<CPointerVar<bm_transfer_lan_t>>()
        val outUri = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val bytes = payloadJson.encodeToByteArray()
        val st = bm_transfer_lan_start(payloadJson, bytes.size.convert(), ttlSeconds.toUInt(), outH.ptr, outUri.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Failed to start LAN pairing"
        bm_error_free(outErr.value)
        val uri = outUri.value?.toKString().orEmpty()
        if (outUri.value != null) bm_string_free(outUri.value)
        val h = outH.value
        if (st != BM_OK || h == null || uri.isEmpty()) {
            if (h != null) bm_transfer_lan_stop(h)
            return Result.failure(RuntimeException(em))
        }
        Result.success(LanPairingSession(h.rawValue.toLong(), uri))
    }

    override fun transferLanStatus(handle: Long): LanPairingStatus = memScoped {
        if (handle == 0L) return LanPairingStatus(LanTransferStates.STOPPED, 0)
        val h = interpretCPointer<bm_transfer_lan_t>(nativeNullPtr + handle)
        val rem = alloc<UIntVar>()
        val st = bm_transfer_lan_status(h, rem.ptr)
        LanPairingStatus(st.toInt(), rem.value.toInt())
    }

    override fun transferLanStop(handle: Long) {
        if (handle == 0L) return
        val h = interpretCPointer<bm_transfer_lan_t>(nativeNullPtr + handle)
        bm_transfer_lan_stop(h)
    }

    override fun transferLanFetch(pairUri: String, timeoutMs: Int): Result<String> = memScoped {
        val outJson = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_transfer_lan_fetch(pairUri, timeoutMs.toUInt(), outJson.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "LAN pairing fetch failed"
        bm_error_free(outErr.value)
        val s = outJson.value?.toKString().orEmpty()
        if (outJson.value != null) bm_string_free(outJson.value)
        if (st == BM_OK && s.isNotEmpty()) Result.success(s) else Result.failure(RuntimeException(em))
    }

    override fun transferOfflineEncode(payloadJson: String, pin: String, maxChunkChars: Int): Result<List<String>> = memScoped {
        val outFrames = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val bytes = payloadJson.encodeToByteArray()
        val st = bm_transfer_offline_encode(
            payloadJson, bytes.size.convert(), pin.ifEmpty { null }, maxChunkChars.toUInt(), outFrames.ptr, outErr.ptr
        )
        val em = outErr.value?.pointed?.message?.toKString() ?: "Offline encode failed"
        bm_error_free(outErr.value)
        val raw = outFrames.value?.toKString().orEmpty()
        if (outFrames.value != null) bm_string_free(outFrames.value)
        if (st == BM_OK) Result.success(raw.lineSequence().map { it.trim() }.filter { it.isNotEmpty() }.toList())
        else Result.failure(RuntimeException(em))
    }

    override fun transferOfflineDecode(frames: List<String>, pin: String): Result<String> = memScoped {
        val outJson = alloc<CPointerVar<ByteVar>>()
        val outErr = alloc<CPointerVar<bm_error_t>>()
        val st = bm_transfer_offline_decode(frames.joinToString("\n"), pin.ifEmpty { null }, outJson.ptr, outErr.ptr)
        val em = outErr.value?.pointed?.message?.toKString() ?: "Offline decode failed"
        bm_error_free(outErr.value)
        val s = outJson.value?.toKString().orEmpty()
        if (outJson.value != null) bm_string_free(outJson.value)
        if (st == BM_OK && s.isNotEmpty()) Result.success(s) else Result.failure(RuntimeException(em))
    }
}
