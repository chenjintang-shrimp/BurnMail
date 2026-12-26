package top.lincube.burnmail.core

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

const val BURNMAIL_URI_SCHEME = "burnmail"
const val BURNMAIL_EXPORT_VERSION = 1

@Serializable
data class ExportedSettingsDto(
    @SerialName("tm") val themeMode: String = ThemeMode.System.name,
    @SerialName("ds") val designStyle: String = MaterialDesignStyle.M3Expressive.name,
    @SerialName("ai") val accentIndex: Int = 0,
    @SerialName("dc") val useDynamicColor: Boolean = true,
    @SerialName("ar") val autoRefreshMinutes: Int = 15,
    @SerialName("ka") val keepAliveEnabled: Boolean = true
)

@Serializable
data class ExportedAccountDto(
    @SerialName("id") val accountId: String = "",
    @SerialName("em") val email: String = "",
    @SerialName("dn") val displayName: String = "",
    @SerialName("pr") val provider: Int = ProviderKinds.IMAP_SMTP,
    @SerialName("ak") val authKind: Int = AuthKinds.PASSWORD,
    @SerialName("pw") val password: String = "",
    @SerialName("at") val accessToken: String = "",
    @SerialName("rt") val refreshToken: String = "",
    @SerialName("te") val tokenExpiresAtMs: Long = 0L,
    @SerialName("ci") val oauthClientId: String = "",
    @SerialName("tn") val oauthTenant: String = "consumers",
    @SerialName("ih") val imapHost: String = "",
    @SerialName("ip") val imapPort: Int = 993,
    @SerialName("sh") val smtpHost: String = "",
    @SerialName("sp") val smtpPort: Int = 465,
    @SerialName("dp") val directProxy: Boolean = false
)

@Serializable
data class BurnMailConfigPayload(
    @SerialName("v") val version: Int = BURNMAIL_EXPORT_VERSION,
    @SerialName("c") val includesCredentials: Boolean = false,
    @SerialName("s") val settings: ExportedSettingsDto? = null,
    @SerialName("a") val accounts: List<ExportedAccountDto> = emptyList()
)

sealed interface BurnMailDeepLink {
    data class ImportConfig(val payload: BurnMailConfigPayload) : BurnMailDeepLink
    data class LanPair(
        val rawUri: String,
        val hosts: String,
        val port: Int
    ) : BurnMailDeepLink
    data class OfflineFrame(
        val rawUri: String,
        val transferId: String,
        val index: Int,
        val total: Int,
        val encrypted: Boolean,
        val hash: String
    ) : BurnMailDeepLink
    data class Compose(
        val to: String = "",
        val subject: String = "",
        val body: String = ""
    ) : BurnMailDeepLink
}

object BurnMailUriCodec {
    private val compactJson = Json {
        encodeDefaults = false
        ignoreUnknownKeys = true
        isLenient = true
    }

    fun buildPayload(
        accounts: List<SavedAccount>,
        settings: BurnMailSettings?,
        includeCredentials: Boolean
    ): BurnMailConfigPayload {
        val exportedAccounts = accounts.map { acc ->
            // For OAuth accounts, strip short-lived access_token (1.5KB+ JWT) whenever refreshToken is available;
            // burnmail_core automatically refreshes a fresh access_token on first sync!
            val exportAt = if (includeCredentials && acc.refreshToken.isEmpty()) acc.accessToken else ""
            val exportTe = if (exportAt.isNotEmpty()) acc.tokenExpiresAtMs else 0L
            ExportedAccountDto(
                accountId = acc.accountId,
                email = acc.email,
                displayName = acc.displayName,
                provider = acc.provider,
                authKind = acc.authKind,
                password = if (includeCredentials) acc.password else "",
                accessToken = exportAt,
                refreshToken = if (includeCredentials) acc.refreshToken else "",
                tokenExpiresAtMs = exportTe,
                oauthClientId = acc.oauthClientId,
                oauthTenant = acc.oauthTenant,
                imapHost = acc.imapHost,
                imapPort = acc.imapPort,
                smtpHost = acc.smtpHost,
                smtpPort = acc.smtpPort,
                directProxy = acc.directProxy
            )
        }
        val exportedSettings = settings?.let { s ->
            ExportedSettingsDto(
                themeMode = s.themeMode.name,
                designStyle = s.designStyle.name,
                accentIndex = s.accentIndex,
                useDynamicColor = s.useDynamicColor,
                autoRefreshMinutes = s.autoRefreshMinutes,
                keepAliveEnabled = s.keepAliveEnabled
            )
        }
        return BurnMailConfigPayload(
            version = BURNMAIL_EXPORT_VERSION,
            includesCredentials = includeCredentials,
            settings = exportedSettings,
            accounts = exportedAccounts
        )
    }

    fun encodePayloadJson(
        accounts: List<SavedAccount>,
        settings: BurnMailSettings?,
        includeCredentials: Boolean
    ): String {
        val payload = buildPayload(accounts, settings, includeCredentials)
        return compactJson.encodeToString(payload)
    }

    fun parsePayloadJson(jsonStr: String): Result<BurnMailConfigPayload> = runCatching {
        val payload = compactJson.decodeFromString<BurnMailConfigPayload>(jsonStr)
        if (payload.version > BURNMAIL_EXPORT_VERSION) {
            error("Unsupported config payload version v${payload.version}")
        }
        payload
    }

    fun encodeImportUri(
        accounts: List<SavedAccount>,
        settings: BurnMailSettings?,
        includeCredentials: Boolean
    ): String {
        val jsonStr = encodePayloadJson(accounts, settings, includeCredentials)
        val encoded = encodeBase64Url(jsonStr.encodeToByteArray())
        return "$BURNMAIL_URI_SCHEME://import?v=$BURNMAIL_EXPORT_VERSION&d=$encoded"
    }

    fun encodeComposeUri(to: String, subject: String = "", body: String = ""): String {
        val parts = ArrayList<String>(3)
        if (to.isNotBlank()) parts.add("to=${percentEncode(to.trim())}")
        if (subject.isNotBlank()) parts.add("subject=${percentEncode(subject)}")
        if (body.isNotBlank()) parts.add("body=${percentEncode(body)}")
        val query = if (parts.isEmpty()) "" else "?" + parts.joinToString("&")
        return "$BURNMAIL_URI_SCHEME://compose$query"
    }

    fun parseUri(rawUri: String): Result<BurnMailDeepLink> {
        val trimmed = rawUri.trim()
        val prefix = "$BURNMAIL_URI_SCHEME://"
        if (!trimmed.startsWith(prefix, ignoreCase = true)) {
            return Result.failure(IllegalArgumentException("Link must start with burnmail://"))
        }
        val rest = trimmed.substring(prefix.length)
        val qIdx = rest.indexOf('?')
        val hostPath = (if (qIdx >= 0) rest.substring(0, qIdx) else rest).trim('/').lowercase()
        val query = if (qIdx >= 0) rest.substring(qIdx + 1) else ""
        val params = parseQueryParams(query)

        return when (hostPath) {
            "pair" -> {
                val hosts = params["h"].orEmpty()
                val port = params["p"]?.toIntOrNull() ?: 0
                val sid = params["s"].orEmpty()
                val key = params["k"].orEmpty()
                if (hosts.isEmpty() || port <= 0 || sid.isEmpty() || key.isEmpty()) {
                    Result.failure(IllegalArgumentException("Incomplete burnmail://pair link"))
                } else {
                    Result.success(BurnMailDeepLink.LanPair(trimmed, hosts, port))
                }
            }
            "import", "config", "sync" -> {
                val data = params["d"] ?: params["data"]
                if (data.isNullOrBlank()) {
                    return Result.failure(IllegalArgumentException("Missing configuration payload (?d=...)"))
                }
                val ver = params["v"]?.toIntOrNull() ?: 1
                val total = params["n"]?.toIntOrNull() ?: 1
                val idx = params["i"]?.toIntOrNull() ?: 1
                val enc = params["e"] == "1" || params["e"].equals("true", ignoreCase = true)
                val hash = params["h"].orEmpty()
                val tid = params["tid"].orEmpty().ifEmpty { hash.ifEmpty { "single" } }
                if (ver >= 2 || total > 1 || enc || hash.isNotEmpty()) {
                    if (idx < 1 || total < 1 || idx > total) {
                        return Result.failure(IllegalArgumentException("Invalid multi-part QR frame index ($idx/$total)"))
                    }
                    return Result.success(
                        BurnMailDeepLink.OfflineFrame(
                            rawUri = trimmed,
                            transferId = tid,
                            index = idx,
                            total = total,
                            encrypted = enc,
                            hash = hash
                        )
                    )
                }
                val bytes = decodeBase64Url(data)
                if (bytes.isEmpty()) {
                    return Result.failure(IllegalArgumentException("Invalid Base64URL payload"))
                }
                parsePayloadJson(bytes.decodeToString()).map { BurnMailDeepLink.ImportConfig(it) }
            }
            "compose", "mailto" -> {
                val to = params["to"].orEmpty()
                val subject = params["subject"].orEmpty()
                val body = params["body"].orEmpty()
                Result.success(BurnMailDeepLink.Compose(to = to, subject = subject, body = body))
            }
            else -> Result.failure(IllegalArgumentException("Unknown burnmail:// action: $hostPath"))
        }
    }

    fun toSavedAccount(dto: ExportedAccountDto, existing: SavedAccount? = null): SavedAccount {
        val email = dto.email.trim().ifEmpty { dto.accountId.trim() }
        val id = dto.accountId.trim().ifEmpty { email }
        val keepExistingCreds = existing != null &&
            dto.password.isEmpty() && dto.accessToken.isEmpty() && dto.refreshToken.isEmpty()
        return SavedAccount(
            accountId = id,
            email = email,
            displayName = dto.displayName.ifEmpty { existing?.displayName ?: email.substringBefore('@') },
            provider = dto.provider,
            authKind = dto.authKind,
            password = if (keepExistingCreds) existing!!.password else dto.password,
            accessToken = if (keepExistingCreds) existing!!.accessToken else dto.accessToken,
            refreshToken = if (keepExistingCreds) existing!!.refreshToken else dto.refreshToken,
            tokenExpiresAtMs = if (keepExistingCreds) existing!!.tokenExpiresAtMs else dto.tokenExpiresAtMs,
            oauthClientId = dto.oauthClientId.ifEmpty { existing?.oauthClientId.orEmpty() },
            oauthTenant = dto.oauthTenant.ifEmpty { existing?.oauthTenant ?: "consumers" },
            imapHost = dto.imapHost.ifEmpty { existing?.imapHost.orEmpty() },
            imapPort = if (dto.imapPort > 0) dto.imapPort else 993,
            smtpHost = dto.smtpHost.ifEmpty { existing?.smtpHost.orEmpty() },
            smtpPort = if (dto.smtpPort > 0) dto.smtpPort else 465,
            directProxy = dto.directProxy
        )
    }

    fun toSettings(dto: ExportedSettingsDto, fallback: BurnMailSettings): BurnMailSettings {
        val mode = ThemeMode.entries.firstOrNull { it.name.equals(dto.themeMode, ignoreCase = true) }
            ?: fallback.themeMode
        val style = MaterialDesignStyle.entries.firstOrNull { it.name.equals(dto.designStyle, ignoreCase = true) }
            ?: fallback.designStyle
        return BurnMailSettings(
            themeMode = mode,
            designStyle = style,
            accentIndex = dto.accentIndex.coerceAtLeast(0),
            useDynamicColor = dto.useDynamicColor,
            autoRefreshMinutes = dto.autoRefreshMinutes.coerceIn(0, 1440),
            keepAliveEnabled = dto.keepAliveEnabled
        )
    }

    private const val B64URL_ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"

    fun encodeBase64Url(bytes: ByteArray): String {
        if (bytes.isEmpty()) return ""
        val sb = StringBuilder((bytes.size * 4 + 2) / 3)
        var i = 0
        while (i < bytes.size) {
            val b0 = bytes[i].toInt() and 0xFF
            val has1 = i + 1 < bytes.size
            val has2 = i + 2 < bytes.size
            val b1 = if (has1) bytes[i + 1].toInt() and 0xFF else 0
            val b2 = if (has2) bytes[i + 2].toInt() and 0xFF else 0

            sb.append(B64URL_ALPHABET[(b0 shr 2) and 0x3F])
            sb.append(B64URL_ALPHABET[((b0 and 0x03) shl 4) or ((b1 shr 4) and 0x0F)])
            if (has1) sb.append(B64URL_ALPHABET[((b1 and 0x0F) shl 2) or ((b2 shr 6) and 0x03)])
            if (has2) sb.append(B64URL_ALPHABET[b2 and 0x3F])
            i += 3
        }
        return sb.toString()
    }

    fun decodeBase64Url(input: String): ByteArray {
        val clean = buildString(input.length) {
            for (c in input) {
                when (c) {
                    '-' -> append('+')
                    '_' -> append('/')
                    in 'A'..'Z', in 'a'..'z', in '0'..'9', '+', '/', '=' -> append(c)
                }
            }
        }
        if (clean.isEmpty()) return ByteArray(0)
        val padded = when (clean.length % 4) {
            2 -> "$clean=="
            3 -> "$clean="
            else -> clean
        }
        return decodeBase64(padded)
    }

    private fun parseQueryParams(query: String): Map<String, String> {
        if (query.isEmpty()) return emptyMap()
        val map = LinkedHashMap<String, String>()
        for (pair in query.split('&')) {
            if (pair.isEmpty()) continue
            val eq = pair.indexOf('=')
            val key = percentDecode(if (eq >= 0) pair.substring(0, eq) else pair).lowercase()
            val value = if (eq >= 0) percentDecode(pair.substring(eq + 1)) else ""
            if (key.isNotEmpty()) map[key] = value
        }
        return map
    }

    private fun percentEncode(text: String): String {
        val bytes = text.encodeToByteArray()
        val hex = "0123456789ABCDEF"
        val sb = StringBuilder(bytes.size + 16)
        for (b in bytes) {
            val v = b.toInt() and 0xFF
            val c = v.toChar()
            if (c in 'A'..'Z' || c in 'a'..'z' || c in '0'..'9' || c == '-' || c == '_' || c == '.' || c == '~') {
                sb.append(c)
            } else {
                sb.append('%').append(hex[v shr 4]).append(hex[v and 0x0F])
            }
        }
        return sb.toString()
    }

    private fun percentDecode(text: String): String {
        val out = ArrayList<Byte>(text.length)
        var i = 0
        while (i < text.length) {
            val c = text[i]
            if (c == '+') {
                out.add(' '.code.toByte())
                i++
            } else if (c == '%' && i + 2 < text.length) {
                val hi = hexVal(text[i + 1])
                val lo = hexVal(text[i + 2])
                if (hi >= 0 && lo >= 0) {
                    out.add(((hi shl 4) or lo).toByte())
                    i += 3
                } else {
                    out.add(c.code.toByte())
                    i++
                }
            } else {
                val b = c.toString().encodeToByteArray()
                for (bb in b) out.add(bb)
                i++
            }
        }
        return out.toByteArray().decodeToString()
    }

    private fun hexVal(c: Char): Int = when (c) {
        in '0'..'9' -> c - '0'
        in 'A'..'F' -> c - 'A' + 10
        in 'a'..'f' -> c - 'a' + 10
        else -> -1
    }
}
