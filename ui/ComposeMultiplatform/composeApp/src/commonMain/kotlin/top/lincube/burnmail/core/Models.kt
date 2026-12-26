package top.lincube.burnmail.core

import kotlinx.serialization.Serializable

object MailFlags {
    const val NONE = 0
    const val SEEN = 1 shl 0
    const val FLAGGED = 1 shl 1
    const val ANSWERED = 1 shl 2
    const val DRAFT = 1 shl 3
    const val DELETED = 1 shl 4
}

object FolderRoles {
    const val CUSTOM = 0
    const val INBOX = 1
    const val SENT = 2
    const val DRAFTS = 3
    const val TRASH = 4
    const val JUNK = 5
    const val ARCHIVE = 6
    const val ALL = 7
}

object ProviderKinds {
    const val IMAP_SMTP = 0
    const val GMAIL = 1
    const val OUTLOOK = 2
}

object AuthKinds {
    const val PASSWORD = 0
    const val OAUTH2_XOAUTH2 = 1
}

object DrawKinds {
    const val FILL_RECT = 0
    const val TEXT = 1
    const val BORDER = 2
    const val IMAGE = 3
    const val LIST_MARKER = 4
    const val PUSH_CLIP = 5
    const val POP_CLIP = 6
}

@Serializable
data class SavedAccount(
    val accountId: String,
    val email: String,
    val displayName: String = "",
    val provider: Int = ProviderKinds.IMAP_SMTP,
    val authKind: Int = AuthKinds.PASSWORD,
    val password: String = "",
    val accessToken: String = "",
    val refreshToken: String = "",
    val tokenExpiresAtMs: Long = 0L,
    val oauthClientId: String = "",
    val oauthTenant: String = "consumers",
    val imapHost: String = "",
    val imapPort: Int = 993,
    val smtpHost: String = "",
    val smtpPort: Int = 465,
    val directProxy: Boolean = false
)

@Serializable
data class FolderInfo(
    val folderId: String,
    val displayName: String,
    val role: Int = FolderRoles.CUSTOM,
    val unreadCount: Int = 0
)

@Serializable
data class MessageSummary(
    val accountId: String = "",
    val folderId: String = "INBOX",
    val uid: String = "",
    val messageId: String = "",
    val fromName: String = "",
    val fromEmail: String = "",
    val subject: String = "",
    val snippet: String = "",
    val dateMs: Long = 0L,
    val flags: Int = 0,
    val hasAttachments: Boolean = false
)

@Serializable
data class AttachmentMeta(
    val partId: String = "",
    val filename: String = "",
    val mimeType: String = "application/octet-stream",
    val contentId: String = "",
    val sizeBytes: Long = 0L,
    val isInline: Boolean = false
)

@Serializable
data class MessageDetail(
    val summary: MessageSummary = MessageSummary(),
    val bodyPlain: String = "",
    val bodyHtml: String = "",
    val attachments: List<AttachmentMeta> = emptyList()
) {
    fun visibleAttachments(): List<AttachmentMeta> =
        attachments.filter { it.partId.isNotEmpty() && !(it.isInline && it.contentId.isNotEmpty()) }

    fun inlineCidParts(): List<Pair<String, String>> =
        attachments.filter { it.partId.isNotEmpty() && it.contentId.isNotEmpty() }
            .map { it.partId to it.contentId }
}

data class DraftAttachment(
    val filename: String,
    val mimeType: String,
    val bytes: ByteArray
)

data class OutgoingAttachment(
    val filename: String,
    val mimeType: String,
    val contentId: String? = null,
    val isInline: Boolean = false,
    val bytes: ByteArray
)

@Serializable
data class InlineAssetDto(
    val filename: String = "asset.png",
    val mimeType: String = "image/png",
    val contentId: String = "",
    val base64: String = ""
)

@Serializable
data class LocalDraftSummary(
    val draftId: String = "",
    val accountId: String = "",
    val to: String = "",
    val subject: String = "",
    val body: String = "",
    val format: String = "markdown",
    val inReplyTo: String = "",
    val updatedMs: Long = 0L,
    val attachmentCount: Int = 0
)

data class LocalDraftDetail(
    val draftId: String = "",
    val accountId: String = "",
    val to: String = "",
    val subject: String = "",
    val body: String = "",
    val format: String = "markdown",
    val inReplyTo: String = "",
    val updatedMs: Long = 0L,
    val attachments: List<DraftAttachment> = emptyList()
)

data class CompiledCompose(
    val html: String,
    val plainText: String,
    val inlineAssets: List<OutgoingAttachment>
)

@Serializable
data class DrawCmd(
    val kind: Int = 0,
    val x: Float = 0f,
    val y: Float = 0f,
    val w: Float = 0f,
    val h: Float = 0f,
    val color: Long = 0xFF000000L,
    val r: Float = 0f,
    val sw: Float = 0f,
    val fs: Float = 15f,
    val fw: Int = 400,
    val italic: Boolean = false,
    val under: Boolean = false,
    val strike: Boolean = false,
    val text: String = "",
    val font: String = "",
    val src: String = ""
)

@Serializable
data class HtmlPaintResult(
    val ok: Boolean = true,
    val width: Float = 0f,
    val height: Float = 0f,
    val commands: List<DrawCmd> = emptyList(),
    val error: String = ""
)

@Serializable
data class TextSelectionRect(
    val x: Float = 0f,
    val y: Float = 0f,
    val w: Float = 0f,
    val h: Float = 0f
)

@Serializable
data class HtmlTextSelection(
    val ok: Boolean = true,
    val text: String = "",
    val rects: List<TextSelectionRect> = emptyList()
)

@Serializable
data class OAuthStartResult(
    val handle: Long = 0L,
    val authUrl: String = "",
    val clientId: String = "",
    val tenant: String = "consumers",
    val port: Int = 0
)

@Serializable
data class OAuthTokensResult(
    val accessToken: String = "",
    val refreshToken: String = "",
    val email: String = "",
    val displayName: String = "",
    val expiresAtMs: Long = 0L
)

@Serializable
enum class ThemeMode {
    System, Light, Dark
}

@Serializable
enum class MaterialDesignStyle(val displayName: String, val shortLabel: String) {
    M3Expressive("Material 3 Expressive", "MD3E"),
    M2Classic("Material Design 2", "MD2"),
    M3Baseline("Material 3", "MD3")
}

@Serializable
data class BurnMailSettings(
    val themeMode: ThemeMode = ThemeMode.System,
    val designStyle: MaterialDesignStyle = MaterialDesignStyle.M3Expressive,
    val accentIndex: Int = 0,
    val useDynamicColor: Boolean = true,
    val autoRefreshMinutes: Int = 15,
    val keepAliveEnabled: Boolean = true
)

val kAutoRefreshPresets = listOf(0, 5, 15, 30, 60)

fun formatAutoRefreshLabel(minutes: Int): String = when {
    minutes <= 0 -> "Off"
    minutes < 60 -> "$minutes min"
    else -> "${minutes / 60} hr"
}

fun formatByteSize(bytes: Long): String {
    val b = bytes.coerceAtLeast(0L)
    return when {
        b < 1024L -> "$b B"
        b < 1024L * 1024L -> {
            val kb10 = (b * 10L) / 1024L
            "${kb10 / 10}.${kb10 % 10} KB"
        }
        else -> {
            val mb100 = (b * 100L) / (1024L * 1024L)
            val frac = (mb100 % 100).toString().padStart(2, '0')
            "${mb100 / 100}.$frac MB"
        }
    }
}

fun sanitizeFilename(raw: String): String {
    val sb = StringBuilder(raw.length)
    for (ch in raw) {
        if (ch.code < 0x20 || ch in "/\\:*?\"<>|") sb.append('_') else sb.append(ch)
    }
    var out = sb.toString().trim('.', ' ')
    if (out.isEmpty()) out = "attachment.bin"
    return out
}

fun guessMimeType(filename: String): String {
    val ext = filename.substringAfterLast('.', "").lowercase()
    return when (ext) {
        "pdf" -> "application/pdf"
        "png" -> "image/png"
        "jpg", "jpeg" -> "image/jpeg"
        "gif" -> "image/gif"
        "webp" -> "image/webp"
        "svg" -> "image/svg+xml"
        "txt", "log", "typ" -> "text/plain"
        "md", "markdown" -> "text/markdown"
        "html", "htm" -> "text/html"
        "json" -> "application/json"
        "csv" -> "text/csv"
        "zip" -> "application/zip"
        "7z" -> "application/x-7z-compressed"
        "gz" -> "application/gzip"
        "doc" -> "application/msword"
        "docx" -> "application/vnd.openxmlformats-officedocument.wordprocessingml.document"
        "xls" -> "application/vnd.ms-excel"
        "xlsx" -> "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
        "ppt" -> "application/vnd.ms-powerpoint"
        "pptx" -> "application/vnd.openxmlformats-officedocument.presentationml.presentation"
        "mp3" -> "audio/mpeg"
        "wav" -> "audio/wav"
        "mp4" -> "video/mp4"
        else -> "application/octet-stream"
    }
}

fun initialsFor(name: String): String {
    val clean = name.trim()
    if (clean.isEmpty()) return "?"
    val first = clean.first()
    return if (first.isLetterOrDigit()) first.uppercase() else clean.take(1)
}

fun escapeHtml(text: String): String {
    val sb = StringBuilder(text.length + 32)
    for (c in text) {
        when (c) {
            '&' -> sb.append("&amp;")
            '<' -> sb.append("&lt;")
            '>' -> sb.append("&gt;")
            '"' -> sb.append("&quot;")
            '\n' -> sb.append("<br/>")
            else -> sb.append(c)
        }
    }
    return sb.toString()
}

fun decodeBase64(input: String): ByteArray {
    val clean = buildString(input.length) {
        for (c in input) {
            if (c in 'A'..'Z' || c in 'a'..'z' || c in '0'..'9' || c == '+' || c == '/' || c == '=') append(c)
        }
    }
    if (clean.isEmpty()) return ByteArray(0)
    val out = ArrayList<Byte>((clean.length * 3) / 4)
    fun v(c: Char): Int = when (c) {
        in 'A'..'Z' -> c - 'A'
        in 'a'..'z' -> c - 'a' + 26
        in '0'..'9' -> c - '0' + 52
        '+' -> 62
        '/' -> 63
        else -> -1
    }
    var i = 0
    while (i + 3 < clean.length) {
        val a = v(clean[i])
        val b = v(clean[i + 1])
        val c = if (clean[i + 2] == '=') -1 else v(clean[i + 2])
        val d = if (clean[i + 3] == '=') -1 else v(clean[i + 3])
        if (a < 0 || b < 0) break
        out.add(((a shl 2) or (b shr 4)).toByte())
        if (c >= 0) {
            out.add((((b and 0xF) shl 4) or (c shr 2)).toByte())
            if (d >= 0) {
                out.add((((c and 0x3) shl 6) or d).toByte())
            }
        }
        i += 4
    }
    return out.toByteArray()
}

fun parseImageDimensions(bytes: ByteArray): Pair<Float, Float>? {
    if (bytes.size < 12) return null
    fun u8(i: Int) = bytes[i].toInt() and 0xFF
    fun u16be(i: Int) = (u8(i) shl 8) or u8(i + 1)
    fun u16le(i: Int) = u8(i) or (u8(i + 1) shl 8)
    fun u32be(i: Int) = (u8(i) shl 24) or (u8(i + 1) shl 16) or (u8(i + 2) shl 8) or u8(i + 3)
    // PNG
    if (bytes.size >= 24 && u8(0) == 0x89 && u8(1) == 0x50 && u8(2) == 0x4E && u8(3) == 0x47) {
        val w = u32be(16)
        val h = u32be(20)
        if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
    }
    // GIF
    if (bytes.size >= 10 && u8(0) == 'G'.code && u8(1) == 'I'.code && u8(2) == 'F'.code) {
        val w = u16le(6)
        val h = u16le(8)
        if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
    }
    // JPEG
    if (u8(0) == 0xFF && u8(1) == 0xD8) {
        var pos = 2
        while (pos + 9 < bytes.size) {
            if (u8(pos) != 0xFF) { pos++; continue }
            val marker = u8(pos + 1)
            pos += 2
            if (marker == 0xD9 || marker == 0xDA) break
            if (marker in 0xC0..0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                val h = u16be(pos + 3)
                val w = u16be(pos + 5)
                if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
                break
            }
            val segLen = u16be(pos)
            if (segLen < 2) break
            pos += segLen
        }
    }
    // WebP
    if (bytes.size >= 30 && u8(0) == 'R'.code && u8(1) == 'I'.code && u8(8) == 'W'.code && u8(9) == 'E'.code) {
        val tag = "${u8(12).toChar()}${u8(13).toChar()}${u8(14).toChar()}${u8(15).toChar()}"
        if (tag == "VP8 " && bytes.size >= 30) {
            val w = u16le(26) and 0x3FFF
            val h = u16le(28) and 0x3FFF
            if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
        } else if (tag == "VP8L" && bytes.size >= 25) {
            val b0 = u8(21); val b1 = u8(22); val b2 = u8(23); val b3 = u8(24)
            val w = 1 + (b0 or ((b1 and 0x3F) shl 8))
            val h = 1 + (((b1 and 0xC0) shr 6) or (b2 shl 2) or ((b3 and 0x0F) shl 10))
            if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
        } else if (tag == "VP8X" && bytes.size >= 30) {
            val w = 1 + (u8(24) or (u8(25) shl 8) or (u8(26) shl 16))
            val h = 1 + (u8(27) or (u8(28) shl 8) or (u8(29) shl 16))
            if (w > 0 && h > 0) return w.toFloat() to h.toFloat()
        }
    }
    return null
}

fun normalizeCidKey(raw: String): String {
    var s = raw.trim()
    if (s.startsWith("cid:", ignoreCase = true)) s = s.substring(4)
    return s.trim('<', '>', ' ').lowercase()
}
