import CBurnMailCore
import Foundation

public enum BurnMailCoreError: LocalizedError {
    case nativeError(code: Int32, message: String)
    case notInitialized

    public var errorDescription: String? {
        switch self {
        case .nativeError(_, let message): return message
        case .notInitialized: return "BurnMail core client is not initialized"
        }
    }
}

/// Safe Swift bridge over the pure C11 ABI (`CBurnMailCore`).
public final class BurnMailCoreBridge {
    private var client: OpaquePointer?
    private let lock = NSRecursiveLock()
    private var watchHandles: [String: OpaquePointer] = [:]
    private var activeLanHandle: OpaquePointer?
    private var tokenRefreshHandler: ((String, String, String, Int64) -> Void)?
    private var watchCallbackHandler: ((String, String, Int32) -> Void)?

    public init(
        dbPath: String,
        onTokenRefreshed: ((String, String, String, Int64) -> Void)? = nil
    ) throws {
        bm_global_init()
        self.tokenRefreshHandler = onTokenRefreshed

        let unmanagedSelf = Unmanaged.passUnretained(self).toOpaque()
        var outClient: OpaquePointer?
        var outErr: UnsafeMutablePointer<bm_error_t>?

        let status: bm_status_t = dbPath.withCString { cPath in
            var opts = bm_client_options_t()
            opts.struct_size = UInt32(MemoryLayout<bm_client_options_t>.size)
            opts.db_path = cPath
            opts.connect_timeout_ms = 15000
            opts.request_timeout_ms = 60000
            opts.proxy.mode = BM_PROXY_SYSTEM
            opts.user_data = unmanagedSelf
            opts.on_token_refreshed = { accountIdPtr, tokensPtr, userData in
                guard let userData, let accountIdPtr, let tokensPtr else { return }
                let bridge = Unmanaged<BurnMailCoreBridge>.fromOpaque(userData).takeUnretainedValue()
                let accId = String(cString: accountIdPtr)
                let t = tokensPtr.pointee
                let access = t.access_token.map { String(cString: $0) } ?? ""
                let refresh = t.refresh_token.map { String(cString: $0) } ?? ""
                bridge.tokenRefreshHandler?(accId, access, refresh, t.expires_at_ms)
            }
            return bm_client_create(&opts, &outClient, &outErr)
        }

        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        self.client = outClient
    }

    deinit {
        stopAllWatches()
        stopLanTransfer()
        if let c = client {
            bm_client_destroy(c)
        }
    }

    // MARK: - Helpers

    private static func consumeError(_ err: UnsafeMutablePointer<bm_error_t>?, fallbackCode: Int32) -> BurnMailCoreError {
        defer { if let err { bm_error_free(err) } }
        if let err {
            let msg = err.pointee.message.map { String(cString: $0) } ?? "BurnMail core error (\(fallbackCode))"
            return .nativeError(code: Int32(err.pointee.code.rawValue), message: msg)
        }
        return .nativeError(code: fallbackCode, message: "BurnMail core error (\(fallbackCode))")
    }

    private static func cStr(_ ptr: UnsafePointer<CChar>?) -> String {
        ptr.map { String(cString: $0) } ?? ""
    }

    private static func mapProvider(_ p: MailProviderKind) -> bm_provider_kind_t {
        switch p {
        case .imapSmtp: return BM_PROVIDER_IMAP_SMTP
        case .gmail: return BM_PROVIDER_GMAIL
        case .outlook: return BM_PROVIDER_OUTLOOK
        }
    }

    private static func mapSecurity(_ s: MailSecurityMode) -> bm_security_mode_t {
        switch s {
        case .implicitTls: return BM_SECURITY_IMPLICIT_TLS
        case .startTls: return BM_SECURITY_STARTTLS
        case .none: return BM_SECURITY_NONE
        }
    }

    private static func mapAddress(_ addr: bm_address_t) -> MailAddress {
        MailAddress(
            displayName: cStr(addr.display_name),
            email: cStr(addr.email)
        )
    }

    private static func mapSummary(_ s: bm_message_summary_t) -> MailMessageSummary {
        var toList: [MailAddress] = []
        if let toPtr = s.to, s.to_count > 0 {
            toList.reserveCapacity(s.to_count)
            for i in 0..<s.to_count {
                toList.append(mapAddress(toPtr[i]))
            }
        }
        return MailMessageSummary(
            accountId: cStr(s.account_id),
            folderId: cStr(s.folder_id),
            uid: cStr(s.message_uid),
            messageId: cStr(s.message_id),
            subject: cStr(s.subject),
            snippet: cStr(s.snippet),
            from: mapAddress(s.from),
            to: toList,
            dateMs: s.date_ms,
            flags: s.flags,
            sizeBytes: s.size_bytes,
            hasAttachments: s.has_attachments
        )
    }

    // MARK: - Accounts

    public func upsertAccount(_ account: MailAccount) throws {
        lock.lock(); defer { lock.unlock() }
        guard let client else { throw BurnMailCoreError.notInitialized }

        var resolvedClientId = account.oauthClientId
        var resolvedTenant = account.oauthTenant
        if account.authKind == .oauth2 && resolvedClientId.isEmpty {
            var cCid: UnsafeMutablePointer<CChar>?
            var cTen: UnsafeMutablePointer<CChar>?
            let prov = account.provider == .gmail ? BM_OAUTH_GMAIL : BM_OAUTH_OUTLOOK
            if bm_oauth_resolve_client_id(prov, &cCid, &cTen, nil) == BM_OK {
                if let cCid { resolvedClientId = String(cString: cCid); bm_string_free(cCid) }
                if let cTen, resolvedTenant.isEmpty { resolvedTenant = String(cString: cTen) }
                if let cTen { bm_string_free(cTen) }
            }
        }

        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status: bm_status_t = account.id.withCString { cId in
            account.email.withCString { cEmail in
                account.displayName.withCString { cName in
                    account.imapHost.withCString { cImapHost in
                        account.smtpHost.withCString { cSmtpHost in
                            account.username.withCString { cUser in
                                account.password.withCString { cPass in
                                    account.accessToken.withCString { cAccess in
                                        account.refreshToken.withCString { cRefresh in
                                            resolvedClientId.withCString { cClientId in
                                                resolvedTenant.withCString { cTenant in
                                                    var oauthCfg = bm_oauth_config_t()
                                                    oauthCfg.struct_size = UInt32(MemoryLayout<bm_oauth_config_t>.size)
                                                    oauthCfg.provider = account.provider == .gmail ? BM_OAUTH_GMAIL : BM_OAUTH_OUTLOOK
                                                    oauthCfg.client_id = resolvedClientId.isEmpty ? nil : cClientId
                                                    oauthCfg.tenant = resolvedTenant.isEmpty ? nil : cTenant

                                                    var cfg = bm_account_config_t()
                                                    cfg.struct_size = UInt32(MemoryLayout<bm_account_config_t>.size)
                                                    cfg.account_id = cId
                                                    cfg.email = cEmail
                                                    cfg.display_name = account.displayName.isEmpty ? nil : cName
                                                    cfg.provider = Self.mapProvider(account.provider)
                                                    cfg.auth_kind = account.authKind == .oauth2 ? BM_AUTH_OAUTH2_XOAUTH2 : BM_AUTH_PASSWORD
                                                    cfg.imap.host = account.imapHost.isEmpty ? nil : cImapHost
                                                    cfg.imap.port = UInt16(max(0, min(65535, account.imapPort)))
                                                    cfg.imap.security = Self.mapSecurity(account.imapSecurity)
                                                    cfg.smtp.host = account.smtpHost.isEmpty ? nil : cSmtpHost
                                                    cfg.smtp.port = UInt16(max(0, min(65535, account.smtpPort)))
                                                    cfg.smtp.security = Self.mapSecurity(account.smtpSecurity)
                                                    cfg.username = account.username.isEmpty ? nil : cUser
                                                    cfg.password = account.password.isEmpty ? nil : cPass
                                                    cfg.access_token = account.accessToken.isEmpty ? nil : cAccess
                                                    cfg.refresh_token = account.refreshToken.isEmpty ? nil : cRefresh
                                                    cfg.token_expires_at_ms = account.tokenExpiresAtMs

                                                    if account.authKind == .oauth2 && !resolvedClientId.isEmpty {
                                                        return withUnsafePointer(to: &oauthCfg) { oauthPtr in
                                                            cfg.oauth = oauthPtr
                                                            return bm_account_upsert(client, &cfg, &outErr)
                                                        }
                                                    } else {
                                                        return bm_account_upsert(client, &cfg, &outErr)
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    public func removeAccount(_ accountId: String) throws {
        lock.lock(); defer { lock.unlock() }
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { bm_account_remove(client, $0, &outErr) }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    public func testAccount(_ accountId: String) throws {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { bm_account_test_connection(client, $0, nil, &outErr) }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    // MARK: - Folders & Messages

    public func listFolders(accountId: String, refreshRemote: Bool) throws -> [MailFolder] {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outList: UnsafeMutablePointer<bm_folder_list_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            bm_list_folders(client, cAcc, refreshRemote, nil, &outList, &outErr)
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outList { bm_folder_list_free(outList) } }
        guard let list = outList?.pointee, let items = list.items else { return [] }
        var result: [MailFolder] = []
        result.reserveCapacity(list.count)
        for i in 0..<list.count {
            let f = items[i]
            result.append(MailFolder(
                accountId: accountId,
                folderId: Self.cStr(f.folder_id),
                displayName: Self.cStr(f.display_name),
                role: MailFolderRole(rawValue: Int(f.role.rawValue)) ?? .custom,
                totalCount: Int(f.total_count),
                unreadCount: Int(f.unread_count)
            ))
        }
        return result
    }

    public func syncFolder(accountId: String, folderId: String, maxInitialFetch: UInt32 = 80) throws {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                bm_sync_folder(client, cAcc, cFolder, maxInitialFetch, nil, nil, nil, &outErr)
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    public func queryMessages(accountId: String, folderId: String, search: String, limit: UInt32 = 200) throws -> [MailMessageSummary] {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outList: UnsafeMutablePointer<bm_message_summary_list_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status: bm_status_t = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                if search.isEmpty {
                    return bm_query_messages(client, cAcc, cFolder, nil, 0, limit, &outList, &outErr)
                } else {
                    return search.withCString { cQuery in
                        bm_query_messages(client, cAcc, cFolder, cQuery, 0, limit, &outList, &outErr)
                    }
                }
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outList { bm_message_summary_list_free(outList) } }
        guard let list = outList?.pointee, let items = list.items else { return [] }
        return (0..<list.count).map { Self.mapSummary(items[$0]) }
    }

    public func queryUnifiedInbox(search: String, limit: UInt32 = 250) throws -> [MailMessageSummary] {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outList: UnsafeMutablePointer<bm_message_summary_list_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status: bm_status_t
        if search.isEmpty {
            status = bm_query_unified_messages(client, BM_FOLDER_INBOX, nil, 0, limit, &outList, &outErr)
        } else {
            status = search.withCString { cQuery in
                bm_query_unified_messages(client, BM_FOLDER_INBOX, cQuery, 0, limit, &outList, &outErr)
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outList { bm_message_summary_list_free(outList) } }
        guard let list = outList?.pointee, let items = list.items else { return [] }
        return (0..<list.count).map { Self.mapSummary(items[$0]) }
    }

    public func fetchMessage(accountId: String, folderId: String, uid: String) throws -> MailMessageDetail {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outDetail: UnsafeMutablePointer<bm_message_detail_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                uid.withCString { cUid in
                    bm_fetch_message(client, cAcc, cFolder, cUid, nil, &outDetail, &outErr)
                }
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outDetail { bm_message_detail_free(outDetail) } }
        guard let d = outDetail?.pointee else {
            throw BurnMailCoreError.nativeError(code: -1, message: "Empty message detail")
        }

        var ccList: [MailAddress] = []
        if let ccPtr = d.cc, d.cc_count > 0 {
            ccList = (0..<d.cc_count).map { Self.mapAddress(ccPtr[$0]) }
        }
        var attList: [MailAttachmentMeta] = []
        var inlineImages: [String: Data] = [:]
        if let attPtr = d.attachments, d.attachment_count > 0 {
            for i in 0..<d.attachment_count {
                let a = attPtr[i]
                let meta = MailAttachmentMeta(
                    partId: Self.cStr(a.part_id),
                    filename: Self.cStr(a.filename),
                    mimeType: Self.cStr(a.mime_type),
                    contentId: Self.cStr(a.content_id),
                    sizeBytes: a.size_bytes,
                    isInline: a.is_inline
                )
                attList.append(meta)
                if !meta.contentId.isEmpty && meta.mimeType.lowercased().hasPrefix("image/") {
                    if let bytes = try? fetchAttachment(accountId: accountId, folderId: folderId, uid: uid, partId: meta.partId) {
                        let cidClean = meta.contentId.trimmingCharacters(in: CharacterSet(charactersIn: "<>"))
                        inlineImages[cidClean] = bytes
                        inlineImages["cid:\(cidClean)"] = bytes
                    }
                }
            }
        }

        return MailMessageDetail(
            summary: Self.mapSummary(d.summary),
            cc: ccList,
            bodyPlain: Self.cStr(d.body_plain),
            bodyHtml: Self.cStr(d.body_html),
            attachments: attList,
            inlineImages: inlineImages
        )
    }

    public func fetchAttachment(accountId: String, folderId: String, uid: String, partId: String) throws -> Data {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outBytes: UnsafeMutablePointer<UInt8>?
        var outLen: Int = 0
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                uid.withCString { cUid in
                    partId.withCString { cPart in
                        bm_fetch_attachment(client, cAcc, cFolder, cUid, cPart, nil, &outBytes, &outLen, &outErr)
                    }
                }
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outBytes { bm_bytes_free(outBytes) } }
        guard let ptr = outBytes, outLen > 0 else { return Data() }
        return Data(bytes: ptr, count: outLen)
    }

    public func setFlags(accountId: String, folderId: String, uid: String, addFlags: UInt32, removeFlags: UInt32) throws {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                uid.withCString { cUid in
                    var uidPtr: UnsafePointer<CChar>? = cUid
                    return bm_set_message_flags(client, cAcc, cFolder, &uidPtr, 1, addFlags, removeFlags, nil, &outErr)
                }
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    // MARK: - Compile & Send

    public func compileMarkdown(_ source: String, darkTheme: Bool) throws -> CompiledPreviewOutput {
        var outCompiled: UnsafeMutablePointer<bm_compiled_markdown_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        var isDarkFlag: Bool = darkTheme
        let status = source.withCString { cSrc in
            withUnsafeMutablePointer(to: &isDarkFlag) { darkPtr in
                var opts = bm_markdown_options_t()
                opts.struct_size = UInt32(MemoryLayout<bm_markdown_options_t>.size)
                opts.flags = UInt32(BM_MD_GFM.rawValue | BM_MD_LATEX_MATH.rawValue | BM_MD_GITHUB_ALERTS.rawValue)
                    | (darkTheme ? UInt32(BM_MD_DARK_THEME.rawValue) : 0)
                opts.math_user_data = UnsafeMutableRawPointer(darkPtr)
                opts.math_renderer = { latexPtr, latexLen, isDisplay, outPngPtr, userData in
                    guard let latexPtr, let outPngPtr, latexLen > 0 else { return false }
                    let rawBytes = UnsafeBufferPointer(start: UnsafeRawPointer(latexPtr).assumingMemoryBound(to: UInt8.self), count: latexLen)
                    guard let latex = String(bytes: rawBytes, encoding: .utf8) else { return false }
                    let dark = userData?.assumingMemoryBound(to: Bool.self).pointee ?? false
                    guard let rendered = AppleMathPngRenderer.render(latex: latex, isDisplay: isDisplay, darkTheme: dark) else {
                        return false
                    }
                    let count = rendered.pngData.count
                    guard let buf = malloc(max(1, count)) else { return false }
                    rendered.pngData.copyBytes(to: buf.assumingMemoryBound(to: UInt8.self), count: count)
                    outPngPtr.pointee.png_bytes = buf.assumingMemoryBound(to: UInt8.self)
                    outPngPtr.pointee.png_len = count
                    outPngPtr.pointee.display_width = rendered.displayWidth
                    outPngPtr.pointee.display_height = rendered.displayHeight
                    outPngPtr.pointee.baseline_px = rendered.baselinePx
                    return true
                }
                opts.math_free = { bytes, _ in
                    if let bytes { free(bytes) }
                }
                return bm_markdown_compile(cSrc, strlen(cSrc), &opts, &outCompiled, &outErr)
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outCompiled { bm_compiled_markdown_free(outCompiled) } }
        return Self.extractCompiledOutput(outCompiled)
    }

    public func compileTypst(_ source: String, darkTheme: Bool) throws -> CompiledPreviewOutput {
        var outCompiled: UnsafeMutablePointer<bm_compiled_markdown_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = source.withCString { cSrc in
            var opts = bm_typst_options_t()
            opts.struct_size = UInt32(MemoryLayout<bm_typst_options_t>.size)
            opts.flags = darkTheme ? UInt32(BM_TYPST_DARK_THEME.rawValue) : 0
            opts.ppi = 192.0
            return bm_typst_compile(cSrc, strlen(cSrc), &opts, &outCompiled, &outErr)
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outCompiled { bm_compiled_markdown_free(outCompiled) } }
        return Self.extractCompiledOutput(outCompiled)
    }

    private static func extractCompiledOutput(_ compiled: UnsafeMutablePointer<bm_compiled_markdown_t>?) -> CompiledPreviewOutput {
        guard let c = compiled?.pointee else {
            return CompiledPreviewOutput(html: "", plainText: "", inlineImages: [:])
        }
        var assets: [String: Data] = [:]
        if let ptr = c.inline_assets, c.inline_asset_count > 0 {
            for i in 0..<c.inline_asset_count {
                let a = ptr[i]
                let cid = cStr(a.content_id).trimmingCharacters(in: CharacterSet(charactersIn: "<>"))
                if let d = a.data, a.data_len > 0 && !cid.isEmpty {
                    let data = Data(bytes: d, count: a.data_len)
                    assets[cid] = data
                    assets["cid:\(cid)"] = data
                }
            }
        }
        return CompiledPreviewOutput(
            html: cStr(c.html),
            plainText: cStr(c.plain_text),
            inlineImages: assets
        )
    }

    public func sendMessage(
        accountId: String,
        toEmails: [String],
        ccEmails: [String],
        subject: String,
        bodyPlain: String,
        bodyHtml: String,
        inReplyTo: String = "",
        attachments: [ComposeAttachment] = [],
        inlineAssets: [String: Data] = [:]
    ) throws {
        guard let client else { throw BurnMailCoreError.notInitialized }

        var cStringsToFree: [UnsafeMutablePointer<CChar>] = []
        var buffersToKeep: [Data] = []
        defer {
            for ptr in cStringsToFree { free(ptr) }
        }
        func dup(_ s: String) -> UnsafePointer<CChar> {
            let ptr = strdup(s)!
            cStringsToFree.append(ptr)
            return UnsafePointer(ptr)
        }

        var toAddrs: [bm_address_t] = toEmails.filter { !$0.isEmpty }.map {
            bm_address_t(display_name: nil, email: dup($0))
        }
        var ccAddrs: [bm_address_t] = ccEmails.filter { !$0.isEmpty }.map {
            bm_address_t(display_name: nil, email: dup($0))
        }

        var cAttachments: [bm_attachment_input_t] = []
        for att in attachments {
            buffersToKeep.append(att.data)
        }
        var inlinePairs: [(String, Data)] = []
        for (cid, data) in inlineAssets where !cid.hasPrefix("cid:") {
            inlinePairs.append((cid, data))
            buffersToKeep.append(data)
        }

        var outErr: UnsafeMutablePointer<bm_error_t>?
        var status: bm_status_t = BM_OK

        // Build attachment descriptors pointing to stable pinned heap copies
        var rawDataPtrs: [UnsafeMutableRawPointer] = []
        defer { for p in rawDataPtrs { free(p) } }

        for att in attachments {
            let raw = malloc(max(1, att.data.count))!
            att.data.copyBytes(to: raw.assumingMemoryBound(to: UInt8.self), count: att.data.count)
            rawDataPtrs.append(raw)
            cAttachments.append(bm_attachment_input_t(
                filename: dup(att.filename),
                mime_type: dup(att.mimeType),
                data: raw.assumingMemoryBound(to: UInt8.self),
                data_len: att.data.count,
                content_id: nil,
                is_inline: false
            ))
        }
        for (cid, data) in inlinePairs {
            let raw = malloc(max(1, data.count))!
            data.copyBytes(to: raw.assumingMemoryBound(to: UInt8.self), count: data.count)
            rawDataPtrs.append(raw)
            cAttachments.append(bm_attachment_input_t(
                filename: dup("\(cid).png"),
                mime_type: dup("image/png"),
                data: raw.assumingMemoryBound(to: UInt8.self),
                data_len: data.count,
                content_id: dup(cid),
                is_inline: true
            ))
        }

        var draft = bm_draft_t()
        draft.struct_size = UInt32(MemoryLayout<bm_draft_t>.size)
        draft.subject = dup(subject)
        draft.body_plain = dup(bodyPlain)
        draft.body_html = bodyHtml.isEmpty ? nil : dup(bodyHtml)
        draft.in_reply_to = inReplyTo.isEmpty ? nil : dup(inReplyTo)

        status = toAddrs.withUnsafeBufferPointer { toBuf in
            ccAddrs.withUnsafeBufferPointer { ccBuf in
                cAttachments.withUnsafeBufferPointer { attBuf in
                    draft.to = toBuf.baseAddress
                    draft.to_count = toBuf.count
                    draft.cc = ccBuf.baseAddress
                    draft.cc_count = ccBuf.count
                    draft.attachments = attBuf.baseAddress
                    draft.attachment_count = attBuf.count
                    return accountId.withCString { cAcc in
                        bm_send_message(client, cAcc, &draft, nil, &outErr)
                    }
                }
            }
        }
        _ = buffersToKeep.count
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    // MARK: - Offline Local Drafts

    public func saveLocalDraft(_ draft: LocalDraftItem) throws -> String {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var cStrings: [UnsafeMutablePointer<CChar>] = []
        var rawPtrs: [UnsafeMutableRawPointer] = []
        defer {
            for p in cStrings { free(p) }
            for p in rawPtrs { free(p) }
        }
        func dupMut(_ s: String) -> UnsafeMutablePointer<CChar>? {
            guard !s.isEmpty else { return nil }
            let p = strdup(s)!
            cStrings.append(p)
            return p
        }

        var cAtts: [bm_local_draft_attachment_t] = []
        for att in draft.attachments {
            let raw = malloc(max(1, att.data.count))!
            att.data.copyBytes(to: raw.assumingMemoryBound(to: UInt8.self), count: att.data.count)
            rawPtrs.append(raw)
            cAtts.append(bm_local_draft_attachment_t(
                filename: dupMut(att.filename),
                mime_type: dupMut(att.mimeType),
                data: raw.assumingMemoryBound(to: UInt8.self),
                data_len: att.data.count
            ))
        }

        var cDraft = bm_local_draft_t()
        cDraft.draft_id = dupMut(draft.id)
        cDraft.account_id = dupMut(draft.accountId)
        cDraft.to = dupMut(draft.to)
        cDraft.cc = dupMut(draft.cc)
        cDraft.bcc = dupMut(draft.bcc)
        cDraft.subject = dupMut(draft.subject)
        cDraft.body = dupMut(draft.body)
        cDraft.format = dupMut(draft.format.rawValue)
        cDraft.in_reply_to = dupMut(draft.inReplyTo)
        cDraft.references = dupMut(draft.references)
        cDraft.updated_ms = draft.updatedMs

        var outId: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = cAtts.withUnsafeMutableBufferPointer { buf in
            cDraft.attachments = buf.baseAddress
            cDraft.attachment_count = buf.count
            return bm_local_draft_save(client, &cDraft, &outId, &outErr)
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outId { bm_string_free(outId) } }
        return Self.cStr(outId)
    }

    public func listLocalDrafts() throws -> [LocalDraftItem] {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outList: UnsafeMutablePointer<bm_local_draft_list_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = bm_local_draft_list(client, nil, &outList, &outErr)
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outList { bm_local_draft_list_free(outList) } }
        guard let list = outList?.pointee, let items = list.items else { return [] }
        return (0..<list.count).map { i in
            let d = items[i]
            return LocalDraftItem(
                id: Self.cStr(d.draft_id),
                accountId: Self.cStr(d.account_id),
                to: Self.cStr(d.to),
                cc: Self.cStr(d.cc),
                bcc: Self.cStr(d.bcc),
                subject: Self.cStr(d.subject),
                body: Self.cStr(d.body),
                format: ComposeFormat(rawValue: Self.cStr(d.format)) ?? .markdown,
                inReplyTo: Self.cStr(d.in_reply_to),
                references: Self.cStr(d.references),
                updatedMs: d.updated_ms,
                attachments: []
            )
        }
    }

    public func getLocalDraft(id: String) throws -> LocalDraftItem {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outDraft: UnsafeMutablePointer<bm_local_draft_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = id.withCString { bm_local_draft_get(client, $0, &outDraft, &outErr) }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outDraft { bm_local_draft_free(outDraft) } }
        guard let d = outDraft?.pointee else {
            throw BurnMailCoreError.nativeError(code: -1, message: "Draft not found")
        }
        var atts: [ComposeAttachment] = []
        if let ptr = d.attachments, d.attachment_count > 0 {
            for i in 0..<d.attachment_count {
                let a = ptr[i]
                let data = (a.data != nil && a.data_len > 0) ? Data(bytes: a.data!, count: a.data_len) : Data()
                atts.append(ComposeAttachment(
                    filename: Self.cStr(a.filename),
                    mimeType: Self.cStr(a.mime_type),
                    data: data
                ))
            }
        }
        return LocalDraftItem(
            id: Self.cStr(d.draft_id),
            accountId: Self.cStr(d.account_id),
            to: Self.cStr(d.to),
            cc: Self.cStr(d.cc),
            bcc: Self.cStr(d.bcc),
            subject: Self.cStr(d.subject),
            body: Self.cStr(d.body),
            format: ComposeFormat(rawValue: Self.cStr(d.format)) ?? .markdown,
            inReplyTo: Self.cStr(d.in_reply_to),
            references: Self.cStr(d.references),
            updatedMs: d.updated_ms,
            attachments: atts
        )
    }

    public func deleteLocalDraft(id: String) throws {
        guard let client else { throw BurnMailCoreError.notInitialized }
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = id.withCString { bm_local_draft_delete(client, $0, &outErr) }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
    }

    // MARK: - IMAP IDLE Watch

    public func startWatch(
        accountId: String,
        folderId: String = "INBOX",
        onEvent: @escaping (String, String, Int32) -> Void
    ) {
        lock.lock(); defer { lock.unlock() }
        guard let client else { return }
        let key = "\(accountId)::\(folderId)"
        if watchHandles[key] != nil { return }
        self.watchCallbackHandler = onEvent

        let unmanagedSelf = Unmanaged.passUnretained(self).toOpaque()
        var handle: OpaquePointer?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = accountId.withCString { cAcc in
            folderId.withCString { cFolder in
                bm_folder_watch_start(client, cAcc, cFolder, { accPtr, folderPtr, kind, userData in
                    guard let userData, let accPtr, let folderPtr else { return }
                    let bridge = Unmanaged<BurnMailCoreBridge>.fromOpaque(userData).takeUnretainedValue()
                    bridge.watchCallbackHandler?(String(cString: accPtr), String(cString: folderPtr), Int32(kind.rawValue))
                }, unmanagedSelf, &handle, &outErr)
            }
        }
        if let outErr { bm_error_free(outErr) }
        if status == BM_OK, let handle {
            watchHandles[key] = handle
        }
    }

    public func stopAllWatches() {
        lock.lock(); defer { lock.unlock() }
        for (_, handle) in watchHandles {
            bm_folder_watch_stop(handle)
        }
        watchHandles.removeAll()
    }

    // MARK: - Config Transfer (LAN AES-256-GCM + Offline PIN Multi-Part QR)

    public func startLanTransfer(payloadJson: String, ttlSeconds: UInt32 = 120) throws -> String {
        stopLanTransfer()
        var handle: OpaquePointer?
        var uriPtr: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = payloadJson.withCString { cJson in
            bm_transfer_lan_start(cJson, strlen(cJson), ttlSeconds, &handle, &uriPtr, &outErr)
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let uriPtr { bm_string_free(uriPtr) } }
        activeLanHandle = handle
        return Self.cStr(uriPtr)
    }

    public func pollLanTransferStatus() -> (state: Int32, remainingSeconds: UInt32) {
        guard let handle = activeLanHandle else { return (Int32(BM_TRANSFER_LAN_STOPPED.rawValue), 0) }
        var rem: UInt32 = 0
        let st = bm_transfer_lan_status(handle, &rem)
        return (Int32(st.rawValue), rem)
    }

    public func stopLanTransfer() {
        if let h = activeLanHandle {
            bm_transfer_lan_stop(h)
            activeLanHandle = nil
        }
    }

    public func fetchLanTransfer(pairUri: String, timeoutMs: UInt32 = 12000) throws -> String {
        var outJson: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = pairUri.withCString { cUri in
            bm_transfer_lan_fetch(cUri, timeoutMs, &outJson, &outErr)
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outJson { bm_string_free(outJson) } }
        return Self.cStr(outJson)
    }

    public func encodeOfflineTransfer(payloadJson: String, pin: String, maxChunkChars: UInt32 = 420) throws -> [String] {
        var outFrames: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = payloadJson.withCString { cJson in
            pin.withCString { cPin in
                bm_transfer_offline_encode(cJson, strlen(cJson), pin.isEmpty ? nil : cPin, maxChunkChars, &outFrames, &outErr)
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outFrames { bm_string_free(outFrames) } }
        return Self.cStr(outFrames).split(separator: "\n").map(String.init)
    }

    public func decodeOfflineTransfer(frames: [String], pin: String) throws -> String {
        let joined = frames.joined(separator: "\n")
        var outJson: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = joined.withCString { cFrames in
            pin.withCString { cPin in
                bm_transfer_offline_decode(cFrames, pin.isEmpty ? nil : cPin, &outJson, &outErr)
            }
        }
        if status != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(status.rawValue))
        }
        defer { if let outJson { bm_string_free(outJson) } }
        return Self.cStr(outJson)
    }

    // MARK: - OAuth2

    public func resolveOutlookClientId() -> (clientId: String, tenant: String) {
        var cidPtr: UnsafeMutablePointer<CChar>?
        var tenPtr: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = bm_oauth_resolve_client_id(BM_OAUTH_OUTLOOK, &cidPtr, &tenPtr, &outErr)
        defer {
            if let cidPtr { bm_string_free(cidPtr) }
            if let tenPtr { bm_string_free(tenPtr) }
            if let outErr { bm_error_free(outErr) }
        }
        if st == BM_OK {
            let cid = Self.cStr(cidPtr)
            let ten = Self.cStr(tenPtr)
            return (cid, ten.isEmpty ? "consumers" : ten)
        }
        return ("6a3782fe-ca02-4ddb-a378-644f19993bc6", "consumers")
    }

    public func buildOutlookAuthRequest(clientId: String, tenant: String, redirectUri: String) throws -> (url: String, state: String, verifier: String) {
        var outReq: UnsafeMutablePointer<bm_oauth_auth_request_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = clientId.withCString { cCid in
            tenant.withCString { cTen in
                redirectUri.withCString { cRedir in
                    var cfg = bm_oauth_config_t()
                    cfg.struct_size = UInt32(MemoryLayout<bm_oauth_config_t>.size)
                    cfg.provider = BM_OAUTH_OUTLOOK
                    cfg.client_id = cCid
                    cfg.tenant = cTen
                    cfg.redirect_uri = cRedir
                    return bm_oauth_build_auth_request(&cfg, &outReq, &outErr)
                }
            }
        }
        if st != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(st.rawValue))
        }
        defer { if let outReq { bm_oauth_auth_request_free(outReq) } }
        guard let r = outReq?.pointee else {
            throw BurnMailCoreError.nativeError(code: -1, message: "Empty OAuth request")
        }
        return (Self.cStr(r.authorize_url), Self.cStr(r.state), Self.cStr(r.code_verifier))
    }

    public func exchangeOutlookCode(clientId: String, tenant: String, redirectUri: String, code: String, verifier: String) throws -> (accessToken: String, refreshToken: String, expiresAtMs: Int64, email: String, name: String) {
        var outTokens: UnsafeMutablePointer<bm_oauth_tokens_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = clientId.withCString { cCid in
            tenant.withCString { cTen in
                redirectUri.withCString { cRedir in
                    code.withCString { cCode in
                        verifier.withCString { cVer in
                            var cfg = bm_oauth_config_t()
                            cfg.struct_size = UInt32(MemoryLayout<bm_oauth_config_t>.size)
                            cfg.provider = BM_OAUTH_OUTLOOK
                            cfg.client_id = cCid
                            cfg.tenant = cTen
                            cfg.redirect_uri = cRedir
                            return bm_oauth_exchange_code(&cfg, cCode, cVer, nil, &outTokens, &outErr)
                        }
                    }
                }
            }
        }
        if st != BM_OK {
            throw Self.consumeError(outErr, fallbackCode: Int32(st.rawValue))
        }
        defer { if let outTokens { bm_oauth_tokens_free(outTokens) } }
        guard let t = outTokens?.pointee else {
            throw BurnMailCoreError.nativeError(code: -1, message: "Empty OAuth tokens")
        }
        return (
            Self.cStr(t.access_token),
            Self.cStr(t.refresh_token),
            t.expires_at_ms,
            Self.cStr(t.account_email),
            Self.cStr(t.account_name)
        )
    }

    // MARK: - HTTP Remote Image Fetch (via BurnMail libcurl stack)

    public static func fetchRemoteUrl(_ url: String) -> Data? {
        var outBytes: UnsafeMutablePointer<UInt8>?
        var outLen: Int = 0
        var outMime: UnsafeMutablePointer<CChar>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let status = url.withCString { cUrl in
            bm_http_fetch_url(cUrl, nil, 8 * 1024 * 1024, 15000, nil, &outBytes, &outLen, &outMime, &outErr)
        }
        defer {
            if let outBytes { bm_bytes_free(outBytes) }
            if let outMime { bm_string_free(outMime) }
            if let outErr { bm_error_free(outErr) }
        }
        guard status == BM_OK, let ptr = outBytes, outLen > 0 else { return nil }
        return Data(bytes: ptr, count: outLen)
    }
}
