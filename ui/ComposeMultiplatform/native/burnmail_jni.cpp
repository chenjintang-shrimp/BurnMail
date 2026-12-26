#include <burnmail/burnmail.h>
#include <jni.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shobjidl.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

JavaVM* g_jvm = nullptr;
jclass  g_callback_cls = nullptr;
jmethodID g_on_token_refreshed = nullptr;
jmethodID g_on_watch_event = nullptr;
std::mutex g_jvm_mu;

struct JsonBuf {
    std::string s;

    void Raw(std::string_view v) { s.append(v.data(), v.size()); }
    void Str(const char* v) {
        s.push_back('"');
        if (v) {
            for (const unsigned char* p = reinterpret_cast<const unsigned char*>(v); *p; ++p) {
                unsigned char c = *p;
                switch (c) {
                    case '"':  s += "\\\""; break;
                    case '\\': s += "\\\\"; break;
                    case '\b': s += "\\b"; break;
                    case '\f': s += "\\f"; break;
                    case '\n': s += "\\n"; break;
                    case '\r': s += "\\r"; break;
                    case '\t': s += "\\t"; break;
                    default:
                        if (c < 0x20) {
                            char buf[8];
                            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                            s += buf;
                        } else {
                            s.push_back(static_cast<char>(c));
                        }
                        break;
                }
            }
        }
        s.push_back('"');
    }
    void Str(std::string_view v) {
        std::string tmp(v);
        Str(tmp.c_str());
    }
    void Int(int64_t v) { s += std::to_string(v); }
    void UInt(uint64_t v) { s += std::to_string(v); }
    void Float(float v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.4g", static_cast<double>(v));
        s += buf;
    }
    void Bool(bool v) { s += v ? "true" : "false"; }
    void Key(const char* k) { Str(k); s.push_back(':'); }
};

std::string JStrToUtf8(JNIEnv* env, jstring js) {
    if (!js) return {};
    const char* chars = env->GetStringUTFChars(js, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(js, chars);
    return out;
}

jstring Utf8ToJStr(JNIEnv* env, const std::string& s) {
    return env->NewStringUTF(s.c_str());
}

std::string Base64Encode(const uint8_t* data, size_t len) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!data || len == 0) return {};
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTab[(v >> 18) & 63]);
        out.push_back(kTab[(v >> 12) & 63]);
        out.push_back((i + 1 < len) ? kTab[(v >> 6) & 63] : '=');
        out.push_back((i + 2 < len) ? kTab[v & 63] : '=');
    }
    return out;
}

std::string ErrorJson(bm_status_t st, bm_error_t* err, const char* fallback) {
    JsonBuf jb;
    jb.Raw("{\"ok\":false,\"status\":");
    jb.Int(static_cast<int64_t>(st));
    jb.Raw(",\"error\":");
    jb.Str((err && err->message && err->message[0]) ? err->message : fallback);
    jb.Raw("}");
    return jb.s;
}

void AppendSummaryJson(JsonBuf& jb, const bm_message_summary_t& m) {
    jb.Raw("{");
    jb.Key("accountId"); jb.Str(m.account_id ? m.account_id : ""); jb.Raw(",");
    jb.Key("folderId");  jb.Str(m.folder_id ? m.folder_id : ""); jb.Raw(",");
    jb.Key("uid");       jb.Str(m.message_uid ? m.message_uid : ""); jb.Raw(",");
    jb.Key("messageId"); jb.Str(m.message_id ? m.message_id : ""); jb.Raw(",");
    jb.Key("fromName");  jb.Str((m.from.display_name && m.from.display_name[0]) ? m.from.display_name : (m.from.email ? m.from.email : "")); jb.Raw(",");
    jb.Key("fromEmail"); jb.Str(m.from.email ? m.from.email : ""); jb.Raw(",");
    jb.Key("subject");   jb.Str(m.subject ? m.subject : ""); jb.Raw(",");
    jb.Key("snippet");   jb.Str(m.snippet ? m.snippet : ""); jb.Raw(",");
    jb.Key("dateMs");    jb.Int(m.date_ms); jb.Raw(",");
    jb.Key("flags");     jb.UInt(m.flags); jb.Raw(",");
    jb.Key("hasAttachments"); jb.Bool(m.has_attachments);
    jb.Raw("}");
}

void BURNMAIL_CALL OnTokenRefreshedBridge(
    const char* account_id,
    const bm_oauth_tokens_t* new_tokens,
    void*
) {
    if (!account_id || !new_tokens) return;
    std::lock_guard<std::mutex> lock(g_jvm_mu);
    if (!g_jvm || !g_callback_cls || !g_on_token_refreshed) return;

    JNIEnv* env = nullptr;
    bool attached = false;
    jint r = g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED) {
#ifdef __ANDROID__
        if (g_jvm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
#else
        if (g_jvm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK) return;
#endif
        attached = true;
    } else if (r != JNI_OK || !env) {
        return;
    }

    jstring j_acc = env->NewStringUTF(account_id);
    jstring j_at  = env->NewStringUTF(new_tokens->access_token ? new_tokens->access_token : "");
    jstring j_rt  = env->NewStringUTF(new_tokens->refresh_token ? new_tokens->refresh_token : "");
    env->CallStaticVoidMethod(g_callback_cls, g_on_token_refreshed, j_acc, j_at, j_rt,
                              static_cast<jlong>(new_tokens->expires_at_ms));
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(j_acc);
    env->DeleteLocalRef(j_at);
    env->DeleteLocalRef(j_rt);

    if (attached) g_jvm->DetachCurrentThread();
}

void BURNMAIL_CALL OnWatchEventBridge(
    const char* account_id,
    const char* folder_id,
    bm_watch_event_kind_t event_kind,
    void*
) {
    if (!account_id || !folder_id) return;
    std::lock_guard<std::mutex> lock(g_jvm_mu);
    if (!g_jvm || !g_callback_cls || !g_on_watch_event) return;

    JNIEnv* env = nullptr;
    bool attached = false;
    jint r = g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED) {
#ifdef __ANDROID__
        if (g_jvm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
#else
        if (g_jvm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK) return;
#endif
        attached = true;
    } else if (r != JNI_OK || !env) {
        return;
    }

    jstring j_acc = env->NewStringUTF(account_id);
    jstring j_fld = env->NewStringUTF(folder_id);
    env->CallStaticVoidMethod(g_callback_cls, g_on_watch_event, j_acc, j_fld, static_cast<jint>(event_kind));
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(j_acc);
    env->DeleteLocalRef(j_fld);

    if (attached) g_jvm->DetachCurrentThread();
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    std::lock_guard<std::mutex> lock(g_jvm_mu);
    g_jvm = vm;
    bm_global_init();
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env) {
        jclass local = env->FindClass("top/lincube/burnmail/core/BurnMailJni");
        if (local) {
            g_callback_cls = reinterpret_cast<jclass>(env->NewGlobalRef(local));
            g_on_token_refreshed = env->GetStaticMethodID(
                g_callback_cls, "onNativeTokenRefreshed",
                "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;J)V");
            g_on_watch_event = env->GetStaticMethodID(
                g_callback_cls, "onNativeWatchEvent",
                "(Ljava/lang/String;Ljava/lang/String;I)V");
            env->DeleteLocalRef(local);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    return JNI_VERSION_1_6;
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeVersion(JNIEnv* env, jclass) {
    return env->NewStringUTF(bm_version_string());
}

JNIEXPORT jlong JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeClientCreate(
    JNIEnv* env, jclass, jstring j_db_path, jboolean direct_proxy
) {
    std::string db = JStrToUtf8(env, j_db_path);
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    opts.db_path = db.c_str();
    opts.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &OnTokenRefreshedBridge;
    opts.user_data = nullptr;

    bm_client_t* cli = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_client_create(&opts, &cli, &err);
    bm_error_free(err);
    if (st != BM_OK || !cli) return 0;
    return reinterpret_cast<jlong>(cli);
}

JNIEXPORT void JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeClientDestroy(
    JNIEnv*, jclass, jlong handle
) {
    if (handle != 0) bm_client_destroy(reinterpret_cast<bm_client_t*>(handle));
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeAccountUpsert(
    JNIEnv* env, jclass, jlong handle,
    jstring j_account_id, jstring j_email, jstring j_display_name,
    jint provider, jint auth_kind,
    jstring j_password, jstring j_access_token, jstring j_refresh_token,
    jlong token_expires_at_ms, jstring j_oauth_client_id, jstring j_oauth_tenant,
    jstring j_imap_host, jint imap_port, jstring j_smtp_host, jint smtp_port
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string account_id = JStrToUtf8(env, j_account_id);
    std::string email      = JStrToUtf8(env, j_email);
    std::string dname      = JStrToUtf8(env, j_display_name);
    std::string password   = JStrToUtf8(env, j_password);
    std::string at         = JStrToUtf8(env, j_access_token);
    std::string rt         = JStrToUtf8(env, j_refresh_token);
    std::string cid        = JStrToUtf8(env, j_oauth_client_id);
    std::string tenant     = JStrToUtf8(env, j_oauth_tenant);
    std::string imap_h     = JStrToUtf8(env, j_imap_host);
    std::string smtp_h     = JStrToUtf8(env, j_smtp_host);

    bm_oauth_config_t oauth_cfg{};
    bool has_oauth = (auth_kind == BM_AUTH_OAUTH2_XOAUTH2) && !cid.empty();
    if (has_oauth) {
        oauth_cfg.struct_size = sizeof(oauth_cfg);
        oauth_cfg.provider = (provider == BM_PROVIDER_GMAIL) ? BM_OAUTH_GMAIL : BM_OAUTH_OUTLOOK;
        oauth_cfg.client_id = cid.c_str();
        oauth_cfg.tenant = tenant.empty() ? "consumers" : tenant.c_str();
    }

    bm_account_config_t cfg{};
    cfg.struct_size         = sizeof(cfg);
    cfg.account_id          = account_id.c_str();
    cfg.email               = email.c_str();
    cfg.display_name        = dname.empty() ? email.c_str() : dname.c_str();
    cfg.provider            = static_cast<bm_provider_kind_t>(provider);
    cfg.auth_kind           = static_cast<bm_auth_kind_t>(auth_kind);
    cfg.password            = password.empty() ? nullptr : password.c_str();
    cfg.access_token        = at.empty() ? nullptr : at.c_str();
    cfg.refresh_token       = rt.empty() ? nullptr : rt.c_str();
    cfg.token_expires_at_ms = static_cast<int64_t>(token_expires_at_ms);
    cfg.oauth               = has_oauth ? &oauth_cfg : nullptr;
    if (!imap_h.empty()) {
        cfg.imap.host = imap_h.c_str();
        cfg.imap.port = static_cast<uint16_t>(imap_port > 0 ? imap_port : 993);
        cfg.imap.security = (cfg.imap.port == 143) ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS;
    }
    if (!smtp_h.empty()) {
        cfg.smtp.host = smtp_h.c_str();
        cfg.smtp.port = static_cast<uint16_t>(smtp_port > 0 ? smtp_port : 465);
        cfg.smtp.security = (cfg.smtp.port == 587) ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS;
    }

    bm_error_t* err = nullptr;
    bm_status_t st = bm_account_upsert(cli, &cfg, &err);
    std::string out = (st == BM_OK) ? "{\"ok\":true}" : ErrorJson(st, err, "Account upsert failed");
    bm_error_free(err);
    return Utf8ToJStr(env, out);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeAccountRemove(
    JNIEnv* env, jclass, jlong handle, jstring j_account_id
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    bm_error_t* err = nullptr;
    bm_status_t st = bm_account_remove(cli, aid.c_str(), &err);
    std::string out = (st == BM_OK) ? "{\"ok\":true}" : ErrorJson(st, err, "Account remove failed");
    bm_error_free(err);
    return Utf8ToJStr(env, out);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeListFolders(
    JNIEnv* env, jclass, jlong handle, jstring j_account_id, jboolean refresh_remote
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    bm_folder_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_list_folders(cli, aid.c_str(), refresh_remote != JNI_FALSE, nullptr, &list, &err);
    if (st != BM_OK || !list) {
        std::string out = ErrorJson(st, err, "List folders failed");
        bm_error_free(err);
        if (list) bm_folder_list_free(list);
        return Utf8ToJStr(env, out);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"folders\":[");
    for (size_t i = 0; i < list->count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& f = list->items[i];
        jb.Raw("{");
        jb.Key("folderId");    jb.Str(f.folder_id ? f.folder_id : ""); jb.Raw(",");
        jb.Key("displayName"); jb.Str(f.display_name ? f.display_name : (f.folder_id ? f.folder_id : "")); jb.Raw(",");
        jb.Key("role");        jb.Int(static_cast<int64_t>(f.role)); jb.Raw(",");
        jb.Key("unreadCount"); jb.UInt(f.unread_count);
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_folder_list_free(list);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeSyncFolder(
    JNIEnv* env, jclass, jlong handle, jstring j_account_id, jstring j_folder_id, jint limit
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    std::string fid = JStrToUtf8(env, j_folder_id);
    bm_error_t* err = nullptr;
    bm_status_t st = bm_sync_folder(cli, aid.c_str(), fid.c_str(),
                                    static_cast<uint32_t>(limit > 0 ? limit : 50),
                                    nullptr, nullptr, nullptr, &err);
    std::string out = (st == BM_OK) ? "{\"ok\":true}" : ErrorJson(st, err, "Sync failed");
    bm_error_free(err);
    return Utf8ToJStr(env, out);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeQueryMessages(
    JNIEnv* env, jclass, jlong handle, jboolean unified,
    jstring j_account_id, jstring j_folder_id, jstring j_search, jint limit
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    std::string fid = JStrToUtf8(env, j_folder_id);
    std::string q   = JStrToUtf8(env, j_search);

    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = unified
        ? bm_query_unified_messages(cli, BM_FOLDER_INBOX, q.empty() ? nullptr : q.c_str(),
                                    0, static_cast<uint32_t>(limit > 0 ? limit : 150), &list, &err)
        : bm_query_messages(cli, aid.c_str(), fid.c_str(), q.empty() ? nullptr : q.c_str(),
                            0, static_cast<uint32_t>(limit > 0 ? limit : 150), &list, &err);
    if (st != BM_OK || !list) {
        std::string out = ErrorJson(st, err, "Query messages failed");
        bm_error_free(err);
        if (list) bm_message_summary_list_free(list);
        return Utf8ToJStr(env, out);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"messages\":[");
    for (size_t i = 0; i < list->count; ++i) {
        if (i > 0) jb.Raw(",");
        AppendSummaryJson(jb, list->items[i]);
    }
    jb.Raw("]}");
    bm_message_summary_list_free(list);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeFetchMessage(
    JNIEnv* env, jclass, jlong handle, jstring j_account_id, jstring j_folder_id, jstring j_uid
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    std::string fid = JStrToUtf8(env, j_folder_id);
    std::string uid = JStrToUtf8(env, j_uid);

    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_fetch_message(cli, aid.c_str(), fid.c_str(), uid.c_str(), nullptr, &detail, &err);
    if (st != BM_OK || !detail) {
        std::string out = ErrorJson(st, err, "Fetch message failed");
        bm_error_free(err);
        if (detail) bm_message_detail_free(detail);
        return Utf8ToJStr(env, out);
    }

    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"summary\":");
    AppendSummaryJson(jb, detail->summary);
    jb.Raw(",\"bodyPlain\":"); jb.Str(detail->body_plain ? detail->body_plain : "");
    jb.Raw(",\"bodyHtml\":");  jb.Str(detail->body_html ? detail->body_html : "");
    jb.Raw(",\"attachments\":[");
    for (size_t i = 0; i < detail->attachment_count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& a = detail->attachments[i];
        jb.Raw("{");
        jb.Key("partId");    jb.Str(a.part_id ? a.part_id : ""); jb.Raw(",");
        jb.Key("filename");  jb.Str(a.filename ? a.filename : ""); jb.Raw(",");
        jb.Key("mimeType");  jb.Str(a.mime_type ? a.mime_type : "application/octet-stream"); jb.Raw(",");
        jb.Key("contentId"); jb.Str(a.content_id ? a.content_id : ""); jb.Raw(",");
        jb.Key("sizeBytes"); jb.UInt(a.size_bytes); jb.Raw(",");
        jb.Key("isInline");  jb.Bool(a.is_inline);
        jb.Raw("}");
    }
    jb.Raw("]}");

    bm_message_detail_free(detail);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jbyteArray JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeFetchAttachment(
    JNIEnv* env, jclass, jlong handle,
    jstring j_account_id, jstring j_folder_id, jstring j_uid, jstring j_part_id
) {
    if (handle == 0) return nullptr;
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    std::string fid = JStrToUtf8(env, j_folder_id);
    std::string uid = JStrToUtf8(env, j_uid);
    std::string pid = JStrToUtf8(env, j_part_id);

    uint8_t* bytes = nullptr;
    size_t len = 0;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_fetch_attachment(cli, aid.c_str(), fid.c_str(), uid.c_str(), pid.c_str(),
                                         nullptr, &bytes, &len, &err);
    bm_error_free(err);
    if (st != BM_OK) {
        if (bytes) bm_bytes_free(bytes);
        return nullptr;
    }
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(len));
    if (arr && bytes && len > 0) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(len), reinterpret_cast<const jbyte*>(bytes));
    }
    if (bytes) bm_bytes_free(bytes);
    return arr;
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeSetMessageFlags(
    JNIEnv* env, jclass, jlong handle,
    jstring j_account_id, jstring j_folder_id, jstring j_uid,
    jint add_flags, jint remove_flags
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid = JStrToUtf8(env, j_account_id);
    std::string fid = JStrToUtf8(env, j_folder_id);
    std::string uid = JStrToUtf8(env, j_uid);
    const char* uids[1] = { uid.c_str() };
    bm_error_t* err = nullptr;
    bm_status_t st = bm_set_message_flags(
        cli, aid.c_str(), fid.c_str(), uids, 1,
        static_cast<uint32_t>(add_flags), static_cast<uint32_t>(remove_flags), nullptr, &err);
    std::string out = (st == BM_OK) ? "{\"ok\":true}" : ErrorJson(st, err, "Flag update failed");
    bm_error_free(err);
    return Utf8ToJStr(env, out);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeSendMessage(
    JNIEnv* env, jclass, jlong handle,
    jstring j_account_id, jstring j_to, jstring j_subject,
    jstring j_body_plain, jstring j_body_html, jstring j_in_reply_to,
    jobjectArray j_att_names, jobjectArray j_att_mimes,
    jobjectArray j_att_cids, jbooleanArray j_att_inline, jobjectArray j_att_bytes
) {
    if (handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Client not initialized\"}");
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string aid   = JStrToUtf8(env, j_account_id);
    std::string to    = JStrToUtf8(env, j_to);
    std::string subj  = JStrToUtf8(env, j_subject);
    std::string plain = JStrToUtf8(env, j_body_plain);
    std::string html  = JStrToUtf8(env, j_body_html);
    std::string reply = JStrToUtf8(env, j_in_reply_to);

    struct OwnedAtt {
        std::string name;
        std::string mime;
        std::string cid;
        bool is_inline = false;
        std::vector<uint8_t> bytes;
    };
    std::vector<OwnedAtt> owned;
    std::vector<bm_attachment_input_t> inputs;

    jsize n = j_att_names ? env->GetArrayLength(j_att_names) : 0;
    jboolean* inl_ptr = (j_att_inline && n > 0) ? env->GetBooleanArrayElements(j_att_inline, nullptr) : nullptr;
    owned.reserve(static_cast<size_t>(n));
    for (jsize i = 0; i < n; ++i) {
        OwnedAtt oa;
        auto* jn = reinterpret_cast<jstring>(env->GetObjectArrayElement(j_att_names, i));
        auto* jm = j_att_mimes ? reinterpret_cast<jstring>(env->GetObjectArrayElement(j_att_mimes, i)) : nullptr;
        auto* jc = j_att_cids  ? reinterpret_cast<jstring>(env->GetObjectArrayElement(j_att_cids, i)) : nullptr;
        auto* jb = j_att_bytes ? reinterpret_cast<jbyteArray>(env->GetObjectArrayElement(j_att_bytes, i)) : nullptr;
        oa.name = JStrToUtf8(env, jn);
        oa.mime = JStrToUtf8(env, jm);
        if (oa.mime.empty()) oa.mime = "application/octet-stream";
        oa.cid  = JStrToUtf8(env, jc);
        oa.is_inline = inl_ptr ? (inl_ptr[i] != JNI_FALSE) : false;
        if (jb) {
            jsize blen = env->GetArrayLength(jb);
            oa.bytes.resize(static_cast<size_t>(blen));
            if (blen > 0) {
                env->GetByteArrayRegion(jb, 0, blen, reinterpret_cast<jbyte*>(oa.bytes.data()));
            }
            env->DeleteLocalRef(jb);
        }
        if (jn) env->DeleteLocalRef(jn);
        if (jm) env->DeleteLocalRef(jm);
        if (jc) env->DeleteLocalRef(jc);
        owned.push_back(std::move(oa));
    }
    if (inl_ptr) env->ReleaseBooleanArrayElements(j_att_inline, inl_ptr, JNI_ABORT);

    inputs.reserve(owned.size());
    for (const auto& oa : owned) {
        bm_attachment_input_t ai{};
        ai.filename   = oa.name.c_str();
        ai.mime_type  = oa.mime.c_str();
        ai.data       = oa.bytes.empty() ? nullptr : oa.bytes.data();
        ai.data_len   = oa.bytes.size();
        ai.content_id = oa.cid.empty() ? nullptr : oa.cid.c_str();
        ai.is_inline  = oa.is_inline;
        inputs.push_back(ai);
    }

    bm_address_t to_addr{ nullptr, to.c_str() };
    bm_draft_t draft{};
    draft.struct_size      = sizeof(draft);
    draft.to               = &to_addr;
    draft.to_count         = 1;
    draft.subject          = subj.c_str();
    draft.body_plain       = plain.c_str();
    draft.body_html        = html.empty() ? nullptr : html.c_str();
    draft.in_reply_to      = reply.empty() ? nullptr : reply.c_str();
    draft.references       = draft.in_reply_to;
    draft.attachments      = inputs.empty() ? nullptr : inputs.data();
    draft.attachment_count = inputs.size();

    bm_error_t* err = nullptr;
    bm_status_t st = bm_send_message(cli, aid.c_str(), &draft, nullptr, &err);
    std::string out = (st == BM_OK) ? "{\"ok\":true}" : ErrorJson(st, err, "Send message failed");
    bm_error_free(err);
    return Utf8ToJStr(env, out);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeCompileCompose(
    JNIEnv* env, jclass, jstring j_source, jboolean is_typst, jboolean dark_theme
) {
    std::string src = JStrToUtf8(env, j_source);
    bm_compiled_markdown_t* res = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = BM_ERR_INTERNAL;
    if (is_typst) {
        bm_typst_options_t topts{};
        topts.struct_size = sizeof(topts);
        topts.flags = BM_TYPST_DEFAULT | (dark_theme ? BM_TYPST_DARK_THEME : 0);
        st = bm_typst_compile(src.data(), src.size(), &topts, &res, &err);
    } else {
        bm_markdown_options_t mopts{};
        mopts.struct_size = sizeof(mopts);
        mopts.flags = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS | (dark_theme ? BM_MD_DARK_THEME : 0);
        st = bm_markdown_compile(src.data(), src.size(), &mopts, &res, &err);
    }
    if (st != BM_OK || !res) {
        std::string out = ErrorJson(st, err, "Compile failed");
        bm_error_free(err);
        if (res) bm_compiled_markdown_free(res);
        return Utf8ToJStr(env, out);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"html\":");
    jb.Str(res->html ? res->html : "");
    jb.Raw(",\"plainText\":");
    jb.Str(res->plain_text ? res->plain_text : "");
    jb.Raw(",\"inlineAssets\":[");
    for (size_t i = 0; i < res->inline_asset_count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& a = res->inline_assets[i];
        jb.Raw("{");
        jb.Key("filename");  jb.Str(a.filename ? a.filename : "asset.png"); jb.Raw(",");
        jb.Key("mimeType");  jb.Str(a.mime_type ? a.mime_type : "image/png"); jb.Raw(",");
        jb.Key("contentId"); jb.Str(a.content_id ? a.content_id : ""); jb.Raw(",");
        jb.Key("base64");    jb.Str(Base64Encode(a.data, a.data_len));
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_compiled_markdown_free(res);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

namespace {

struct JniFontEntry {
    std::string family;
    float size_px = 15.0f;
    int32_t weight = 400;
    bool italic = false;
    bool underline = false;
    bool linethrough = false;
};

struct JniHtmlDoc {
    bm_html_doc_t* doc = nullptr;
    std::vector<JniFontEntry> fonts;
    std::unordered_map<std::string, std::pair<float, float>> image_sizes;
};

uint32_t PackArgb(const bm_color_t& c) {
    return (static_cast<uint32_t>(c.a) << 24)
         | (static_cast<uint32_t>(c.r) << 16)
         | (static_cast<uint32_t>(c.g) << 8)
         | static_cast<uint32_t>(c.b);
}

uintptr_t BURNMAIL_CALL JniCreateFont(const bm_font_desc_t* desc, bm_font_metrics_t* out, void* ud) {
    auto* wrap = static_cast<JniHtmlDoc*>(ud);
    JniFontEntry fe;
    if (desc) {
        fe.family = desc->family ? desc->family : "sans-serif";
        fe.size_px = desc->size_px > 1.0f ? desc->size_px : 15.0f;
        fe.weight = desc->weight > 0 ? desc->weight : 400;
        fe.italic = desc->italic;
        fe.underline = desc->underline;
        fe.linethrough = desc->linethrough;
    }
    if (out) {
        out->height   = fe.size_px * 1.32f;
        out->ascent   = fe.size_px * 1.02f;
        out->descent  = fe.size_px * 0.30f;
        out->x_height = fe.size_px * 0.52f;
    }
    wrap->fonts.push_back(std::move(fe));
    return static_cast<uintptr_t>(wrap->fonts.size());
}

void BURNMAIL_CALL JniDeleteFont(uintptr_t, void*) {}

float BURNMAIL_CALL JniMeasureText(const char* text_utf8, uintptr_t fh, void* ud) {
    if (!text_utf8 || !text_utf8[0]) return 0.0f;
    auto* wrap = static_cast<JniHtmlDoc*>(ud);
    float px = 15.0f;
    bool bold = false;
    if (fh >= 1 && fh <= wrap->fonts.size()) {
        px = wrap->fonts[fh - 1].size_px;
        bold = wrap->fonts[fh - 1].weight >= 600;
    }
    float total = 0.0f;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(text_utf8);
    while (*p) {
        uint32_t cp = 0;
        if (*p < 0x80) { cp = *p++; }
        else if ((*p & 0xE0) == 0xC0 && p[1]) { cp = ((*p & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
        else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) { cp = ((*p & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3; }
        else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) { cp = ((*p & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F); p += 4; }
        else { ++p; continue; }

        if (cp >= 0x2E80 && cp <= 0xFFFF) {
            total += px * 1.02f;
        } else if (cp == ' ') {
            total += px * 0.30f;
        } else if (cp == 'i' || cp == 'l' || cp == 'I' || cp == '.' || cp == ',' || cp == ':' || cp == ';') {
            total += px * 0.32f;
        } else if (cp == 'W' || cp == 'M' || cp == 'm' || cp == 'w') {
            total += px * (bold ? 0.88f : 0.82f);
        } else {
            total += px * (bold ? 0.60f : 0.56f);
        }
    }
    return total;
}

void BURNMAIL_CALL JniGetImageSize(const char* src, const char*, float* out_w, float* out_h, void* ud) {
    auto* wrap = static_cast<JniHtmlDoc*>(ud);
    if (src && wrap) {
        auto it = wrap->image_sizes.find(src);
        if (it != wrap->image_sizes.end()) {
            if (out_w) *out_w = it->second.first;
            if (out_h) *out_h = it->second.second;
            return;
        }
    }
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
}

} // namespace

JNIEXPORT jlong JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocCreate(
    JNIEnv* env, jclass, jstring j_html, jstring j_base_url,
    jobjectArray j_img_srcs, jfloatArray j_img_ws, jfloatArray j_img_hs
) {
    std::string html = JStrToUtf8(env, j_html);
    std::string base = JStrToUtf8(env, j_base_url);
    auto* wrap = new JniHtmlDoc();

    if (j_img_srcs && j_img_ws && j_img_hs) {
        jsize n = env->GetArrayLength(j_img_srcs);
        jfloat* ws = env->GetFloatArrayElements(j_img_ws, nullptr);
        jfloat* hs = env->GetFloatArrayElements(j_img_hs, nullptr);
        for (jsize i = 0; i < n; ++i) {
            auto* js = reinterpret_cast<jstring>(env->GetObjectArrayElement(j_img_srcs, i));
            std::string key = JStrToUtf8(env, js);
            if (js) env->DeleteLocalRef(js);
            if (!key.empty()) wrap->image_sizes[key] = { ws[i], hs[i] };
        }
        env->ReleaseFloatArrayElements(j_img_ws, ws, JNI_ABORT);
        env->ReleaseFloatArrayElements(j_img_hs, hs, JNI_ABORT);
    }

    bm_html_host_t host{};
    host.struct_size          = sizeof(host);
    host.default_font_family  = "sans-serif";
    host.default_font_size_px = 15.0f;
    host.dpi                  = 96.0f;
    host.create_font          = &JniCreateFont;
    host.delete_font          = &JniDeleteFont;
    host.measure_text         = &JniMeasureText;
    host.get_image_size       = &JniGetImageSize;
    host.user_data            = wrap;

    bm_error_t* err = nullptr;
    bm_status_t st = bm_html_doc_create(html.c_str(), base.empty() ? nullptr : base.c_str(), &host, &wrap->doc, &err);
    bm_error_free(err);
    if (st != BM_OK || !wrap->doc) {
        delete wrap;
        return 0;
    }
    return reinterpret_cast<jlong>(wrap);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocLayoutAndPaint(
    JNIEnv* env, jclass, jlong doc_handle, jfloat viewport_width
) {
    if (doc_handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Null HTML doc\"}");
    auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
    float cw = 0.0f, ch = 0.0f;
    bm_html_doc_layout(wrap->doc, std::max(120.0f, static_cast<float>(viewport_width)), &cw, &ch);

    bm_draw_list_t* dl = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_html_doc_paint(wrap->doc, 0.0f, 0.0f, nullptr, &dl, &err);
    if (st != BM_OK || !dl) {
        std::string out = ErrorJson(st, err, "HTML paint failed");
        bm_error_free(err);
        if (dl) bm_draw_list_free(dl);
        return Utf8ToJStr(env, out);
    }

    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"width\":"); jb.Float(cw);
    jb.Raw(",\"height\":"); jb.Float(ch);
    jb.Raw(",\"commands\":[");
    for (size_t i = 0; i < dl->count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& c = dl->commands[i];
        JniFontEntry fe;
        if (c.font_handle >= 1 && c.font_handle <= wrap->fonts.size()) {
            fe = wrap->fonts[c.font_handle - 1];
        }
        float rad = std::max({ c.radius.top_left_x, c.radius.top_right_x, c.borders.radius.top_left_x });
        float sw  = std::max({ c.borders.top.width, c.borders.left.width, c.borders.bottom.width, c.borders.right.width });
        uint32_t col = PackArgb(c.color);
        if (c.kind == BM_DRAW_BORDER) {
            if (c.borders.top.width > 0) col = PackArgb(c.borders.top.color);
            else if (c.borders.left.width > 0) col = PackArgb(c.borders.left.color);
            else if (c.borders.bottom.width > 0) col = PackArgb(c.borders.bottom.color);
            else if (c.borders.right.width > 0) col = PackArgb(c.borders.right.color);
        }

        jb.Raw("{");
        jb.Key("kind");   jb.Int(static_cast<int64_t>(c.kind)); jb.Raw(",");
        jb.Key("x");      jb.Float(c.rect.x); jb.Raw(",");
        jb.Key("y");      jb.Float(c.rect.y); jb.Raw(",");
        jb.Key("w");      jb.Float(c.rect.width); jb.Raw(",");
        jb.Key("h");      jb.Float(c.rect.height); jb.Raw(",");
        jb.Key("color");  jb.UInt(col); jb.Raw(",");
        jb.Key("r");      jb.Float(rad); jb.Raw(",");
        jb.Key("sw");     jb.Float(sw); jb.Raw(",");
        jb.Key("fs");     jb.Float(fe.size_px); jb.Raw(",");
        jb.Key("fw");     jb.Int(fe.weight); jb.Raw(",");
        jb.Key("italic"); jb.Bool(fe.italic); jb.Raw(",");
        jb.Key("under");  jb.Bool(fe.underline); jb.Raw(",");
        jb.Key("strike"); jb.Bool(fe.linethrough); jb.Raw(",");
        jb.Key("text");   jb.Str(c.text ? c.text : ""); jb.Raw(",");
        jb.Key("font");   jb.Str(fe.family); jb.Raw(",");
        jb.Key("src");    jb.Str(c.src ? c.src : "");
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_draw_list_free(dl);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocHitTestLink(
    JNIEnv* env, jclass, jlong doc_handle, jfloat x, jfloat y
) {
    if (doc_handle == 0) return nullptr;
    auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
    char* url = bm_html_doc_hit_test_link(wrap->doc, x, y);
    if (!url) return nullptr;
    jstring js = env->NewStringUTF(url);
    bm_string_free(url);
    return js;
}

static std::string SelectionToJson(bm_text_selection_t* sel) {
    if (!sel) return "{\"ok\":true,\"text\":\"\",\"rects\":[]}";
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"text\":");
    jb.Str(sel->selected_text ? sel->selected_text : "");
    jb.Raw(",\"rects\":[");
    for (size_t i = 0; i < sel->rect_count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& r = sel->rects[i];
        jb.Raw("{");
        jb.Key("x"); jb.Float(r.x); jb.Raw(",");
        jb.Key("y"); jb.Float(r.y); jb.Raw(",");
        jb.Key("w"); jb.Float(r.width); jb.Raw(",");
        jb.Key("h"); jb.Float(r.height);
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_text_selection_free(sel);
    return jb.s;
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocSelectRange(
    JNIEnv* env, jclass, jlong doc_handle, jfloat anchor_x, jfloat anchor_y, jfloat focus_x, jfloat focus_y
) {
    if (doc_handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"text\":\"\",\"rects\":[]}");
    auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_range(wrap->doc, anchor_x, anchor_y, focus_x, focus_y, &sel, &err);
    bm_error_free(err);
    return Utf8ToJStr(env, SelectionToJson(sel));
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocSelectWord(
    JNIEnv* env, jclass, jlong doc_handle, jfloat x, jfloat y
) {
    if (doc_handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"text\":\"\",\"rects\":[]}");
    auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_word(wrap->doc, x, y, &sel, &err);
    bm_error_free(err);
    return Utf8ToJStr(env, SelectionToJson(sel));
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocSelectAll(
    JNIEnv* env, jclass, jlong doc_handle
) {
    if (doc_handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"text\":\"\",\"rects\":[]}");
    auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_all(wrap->doc, &sel, &err);
    bm_error_free(err);
    return Utf8ToJStr(env, SelectionToJson(sel));
}

JNIEXPORT void JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHtmlDocDestroy(
    JNIEnv*, jclass, jlong doc_handle
) {
    if (doc_handle != 0) {
        auto* wrap = reinterpret_cast<JniHtmlDoc*>(doc_handle);
        if (wrap->doc) bm_html_doc_destroy(wrap->doc);
        delete wrap;
    }
}

JNIEXPORT jbyteArray JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeHttpFetchUrl(
    JNIEnv* env, jclass, jstring j_url, jboolean direct_proxy, jint max_bytes
) {
    std::string url = JStrToUtf8(env, j_url);
    bm_proxy_config_t proxy{};
    proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    uint8_t* bytes = nullptr;
    size_t len = 0;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_http_fetch_url(
        url.c_str(), &proxy, static_cast<size_t>(max_bytes > 0 ? max_bytes : 8 * 1024 * 1024),
        12000, nullptr, &bytes, &len, nullptr, &err);
    bm_error_free(err);
    if (st != BM_OK || !bytes || len == 0) {
        if (bytes) bm_bytes_free(bytes);
        return nullptr;
    }
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(len));
    if (arr) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(len), reinterpret_cast<const jbyte*>(bytes));
    }
    bm_bytes_free(bytes);
    return arr;
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeOAuthStartOutlook(
    JNIEnv* env, jclass, jboolean direct_proxy
) {
    char* cid = nullptr;
    char* tenant = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_oauth_resolve_client_id(BM_OAUTH_OUTLOOK, &cid, &tenant, &err);
    if (st != BM_OK || !cid) {
        std::string out = ErrorJson(st, err, "Outlook OAuth client_id unavailable");
        bm_error_free(err);
        bm_string_free(cid);
        bm_string_free(tenant);
        return Utf8ToJStr(env, out);
    }
    bm_oauth_config_t cfg{};
    cfg.struct_size = sizeof(cfg);
    cfg.provider    = BM_OAUTH_OUTLOOK;
    cfg.client_id   = cid;
    cfg.tenant      = (tenant && tenant[0]) ? tenant : "consumers";
    cfg.proxy.mode  = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;

    bm_oauth_loopback_t* lb = nullptr;
    char* auth_url = nullptr;
    st = bm_oauth_loopback_start(&cfg, 0, &lb, &auth_url, &err);
    if (st != BM_OK || !lb || !auth_url) {
        std::string out = ErrorJson(st, err, "Failed to start OAuth loopback");
        bm_error_free(err);
        bm_oauth_loopback_free(lb);
        bm_string_free(auth_url);
        bm_string_free(cid);
        bm_string_free(tenant);
        return Utf8ToJStr(env, out);
    }

    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"handle\":"); jb.Int(reinterpret_cast<int64_t>(lb));
    jb.Raw(",\"authUrl\":"); jb.Str(auth_url);
    jb.Raw(",\"clientId\":"); jb.Str(cid);
    jb.Raw(",\"tenant\":"); jb.Str(cfg.tenant);
    jb.Raw(",\"port\":"); jb.Int(bm_oauth_loopback_port(lb));
    jb.Raw("}");

    bm_error_free(err);
    bm_string_free(auth_url);
    bm_string_free(cid);
    bm_string_free(tenant);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeOAuthFinish(
    JNIEnv* env, jclass, jlong lb_handle, jint timeout_ms
) {
    if (lb_handle == 0) return Utf8ToJStr(env, "{\"ok\":false,\"error\":\"Invalid loopback handle\"}");
    auto* lb = reinterpret_cast<bm_oauth_loopback_t*>(lb_handle);
    bm_oauth_tokens_t* tok = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_oauth_loopback_finish(
        lb, static_cast<uint32_t>(timeout_ms > 0 ? timeout_ms : 180000), nullptr, &tok, &err);
    bm_oauth_loopback_free(lb);

    if (st != BM_OK || !tok) {
        std::string out = ErrorJson(st, err, "OAuth sign-in failed or timed out");
        bm_error_free(err);
        if (tok) bm_oauth_tokens_free(tok);
        return Utf8ToJStr(env, out);
    }

    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"accessToken\":"); jb.Str(tok->access_token ? tok->access_token : "");
    jb.Raw(",\"refreshToken\":"); jb.Str(tok->refresh_token ? tok->refresh_token : "");
    jb.Raw(",\"email\":"); jb.Str(tok->account_email ? tok->account_email : "");
    jb.Raw(",\"displayName\":"); jb.Str(tok->account_name ? tok->account_name : "");
    jb.Raw(",\"expiresAtMs\":"); jb.Int(tok->expires_at_ms);
    jb.Raw("}");
    bm_oauth_tokens_free(tok);
    bm_error_free(err);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT void JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeOAuthCancel(
    JNIEnv*, jclass, jlong lb_handle
) {
    if (lb_handle != 0) bm_oauth_loopback_cancel(reinterpret_cast<bm_oauth_loopback_t*>(lb_handle));
}

JNIEXPORT jlong JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeWatchStart(
    JNIEnv* env, jclass, jlong handle, jstring j_acc, jstring j_folder
) {
    if (handle == 0) return 0;
    auto* cli = reinterpret_cast<bm_client_t*>(handle);
    std::string acc = JStrToUtf8(env, j_acc);
    std::string fld = JStrToUtf8(env, j_folder);
    bm_watch_handle_t* watch = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_folder_watch_start(
        cli, acc.c_str(), fld.c_str(), &OnWatchEventBridge, nullptr, &watch, &err);
    bm_error_free(err);
    if (st != BM_OK || !watch) return 0;
    return reinterpret_cast<jlong>(watch);
}

JNIEXPORT void JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeWatchStop(
    JNIEnv*, jclass, jlong watch_handle
) {
    if (watch_handle != 0) bm_folder_watch_stop(reinterpret_cast<bm_watch_handle_t*>(watch_handle));
}

#ifdef _WIN32
namespace {
std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string WideToUtf8(const wchar_t* w) {
    if (!w || !w[0]) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}
} // namespace
#endif

JNIEXPORT jobjectArray JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativePickFiles(
    JNIEnv* env, jclass, jstring title_js
) {
    jclass str_cls = env->FindClass("java/lang/String");
    std::vector<std::string> results;

#ifdef _WIN32
    std::wstring title = Utf8ToWide(JStrToUtf8(env, title_js));
    HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool should_uninit = SUCCEEDED(hr_init);

    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
        }
        if (!title.empty()) dlg->SetTitle(title.c_str());

        HWND owner = GetActiveWindow();
        if (!owner) owner = GetForegroundWindow();
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItemArray* arr = nullptr;
            if (SUCCEEDED(dlg->GetResults(&arr)) && arr) {
                DWORD count = 0;
                arr->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(arr->GetItemAt(i, &item)) && item) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                            results.push_back(WideToUtf8(path));
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                arr->Release();
            }
        }
        dlg->Release();
    }

    if (should_uninit) CoUninitialize();
#else
    (void)title_js;
#endif

    jobjectArray out = env->NewObjectArray(static_cast<jsize>(results.size()), str_cls, nullptr);
    for (size_t i = 0; i < results.size(); ++i) {
        env->SetObjectArrayElement(out, static_cast<jsize>(i), Utf8ToJStr(env, results[i]));
    }
    return out;
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeSaveFile(
    JNIEnv* env, jclass, jstring title_js, jstring suggested_js
) {
#ifdef _WIN32
    std::wstring title = Utf8ToWide(JStrToUtf8(env, title_js));
    std::wstring suggested = Utf8ToWide(JStrToUtf8(env, suggested_js));
    HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool should_uninit = SUCCEEDED(hr_init);

    std::string chosen;
    IFileSaveDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM);
        }
        if (!title.empty()) dlg->SetTitle(title.c_str());
        if (!suggested.empty()) dlg->SetFileName(suggested.c_str());

        HWND owner = GetActiveWindow();
        if (!owner) owner = GetForegroundWindow();
        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    chosen = WideToUtf8(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }

    if (should_uninit) CoUninitialize();
    if (!chosen.empty()) return Utf8ToJStr(env, chosen);
    return nullptr;
#else
    (void)env; (void)title_js; (void)suggested_js;
    return nullptr;
#endif
}

// ============================================================================
// Offline Local Drafts (SQLite-persisted, independent of remote IMAP)
// ============================================================================
JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeLocalDraftSave(
    JNIEnv* env, jclass, jlong handle,
    jstring draft_id_js, jstring account_id_js, jstring to_js, jstring subject_js,
    jstring body_js, jstring format_js, jstring in_reply_to_js,
    jobjectArray att_names, jobjectArray att_mimes, jobjectArray att_bytes
) {
    bm_client_t* cli = reinterpret_cast<bm_client_t*>(handle);
    if (!cli) return Utf8ToJStr(env, ErrorJson(BM_ERR_INVALID_ARG, nullptr, "Client not open"));

    std::string draft_id    = JStrToUtf8(env, draft_id_js);
    std::string account_id  = JStrToUtf8(env, account_id_js);
    std::string to_s        = JStrToUtf8(env, to_js);
    std::string subject_s   = JStrToUtf8(env, subject_js);
    std::string body_s      = JStrToUtf8(env, body_js);
    std::string format_s    = JStrToUtf8(env, format_js);
    std::string reply_to_s  = JStrToUtf8(env, in_reply_to_js);

    struct OwnedAtt { std::string name, mime; std::vector<uint8_t> bytes; };
    std::vector<OwnedAtt> owned_atts;
    if (att_names && att_bytes) {
        jsize n = env->GetArrayLength(att_names);
        owned_atts.reserve(static_cast<size_t>(n));
        for (jsize i = 0; i < n; ++i) {
            auto jn = static_cast<jstring>(env->GetObjectArrayElement(att_names, i));
            auto jm = att_mimes ? static_cast<jstring>(env->GetObjectArrayElement(att_mimes, i)) : nullptr;
            auto jb = static_cast<jbyteArray>(env->GetObjectArrayElement(att_bytes, i));
            OwnedAtt oa;
            oa.name = JStrToUtf8(env, jn);
            oa.mime = jm ? JStrToUtf8(env, jm) : "application/octet-stream";
            if (jb) {
                jsize len = env->GetArrayLength(jb);
                if (len > 0) {
                    oa.bytes.resize(static_cast<size_t>(len));
                    env->GetByteArrayRegion(jb, 0, len, reinterpret_cast<jbyte*>(oa.bytes.data()));
                }
                env->DeleteLocalRef(jb);
            }
            if (jn) env->DeleteLocalRef(jn);
            if (jm) env->DeleteLocalRef(jm);
            owned_atts.push_back(std::move(oa));
        }
    }

    std::vector<bm_local_draft_attachment_t> c_atts;
    c_atts.reserve(owned_atts.size());
    for (auto& oa : owned_atts) {
        bm_local_draft_attachment_t ca{};
        ca.filename  = const_cast<char*>(oa.name.c_str());
        ca.mime_type = const_cast<char*>(oa.mime.c_str());
        ca.data      = oa.bytes.empty() ? nullptr : oa.bytes.data();
        ca.data_len  = oa.bytes.size();
        c_atts.push_back(ca);
    }

    bm_local_draft_t cd{};
    cd.draft_id         = draft_id.empty() ? nullptr : const_cast<char*>(draft_id.c_str());
    cd.account_id       = account_id.empty() ? nullptr : const_cast<char*>(account_id.c_str());
    cd.to               = const_cast<char*>(to_s.c_str());
    cd.subject          = const_cast<char*>(subject_s.c_str());
    cd.body             = const_cast<char*>(body_s.c_str());
    cd.format           = const_cast<char*>(format_s.empty() ? "markdown" : format_s.c_str());
    cd.in_reply_to      = const_cast<char*>(reply_to_s.c_str());
    cd.attachments      = c_atts.empty() ? nullptr : c_atts.data();
    cd.attachment_count = c_atts.size();

    char* saved_id = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_save(cli, &cd, &saved_id, &err);
    if (st != BM_OK) {
        std::string res = ErrorJson(st, err, "Failed to save draft");
        bm_error_free(err);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"draftId\":");
    jb.Str(saved_id ? saved_id : "");
    jb.Raw("}");
    bm_string_free(saved_id);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeLocalDraftList(
    JNIEnv* env, jclass, jlong handle, jstring account_id_js
) {
    bm_client_t* cli = reinterpret_cast<bm_client_t*>(handle);
    if (!cli) return Utf8ToJStr(env, ErrorJson(BM_ERR_INVALID_ARG, nullptr, "Client not open"));
    std::string acc = JStrToUtf8(env, account_id_js);
    bm_local_draft_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_list(cli, acc.empty() ? nullptr : acc.c_str(), &list, &err);
    if (st != BM_OK || !list) {
        std::string res = ErrorJson(st, err, "Failed to list drafts");
        bm_error_free(err);
        if (list) bm_local_draft_list_free(list);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,\"drafts\":[");
    for (size_t i = 0; i < list->count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& d = list->items[i];
        jb.Raw("{");
        jb.Key("draftId");         jb.Str(d.draft_id ? d.draft_id : ""); jb.Raw(",");
        jb.Key("accountId");       jb.Str(d.account_id ? d.account_id : ""); jb.Raw(",");
        jb.Key("to");              jb.Str(d.to ? d.to : ""); jb.Raw(",");
        jb.Key("subject");         jb.Str(d.subject ? d.subject : ""); jb.Raw(",");
        jb.Key("body");            jb.Str(d.body ? d.body : ""); jb.Raw(",");
        jb.Key("format");          jb.Str(d.format ? d.format : "markdown"); jb.Raw(",");
        jb.Key("inReplyTo");       jb.Str(d.in_reply_to ? d.in_reply_to : ""); jb.Raw(",");
        jb.Key("updatedMs");       jb.Int(d.updated_ms); jb.Raw(",");
        jb.Key("attachmentCount"); jb.UInt(static_cast<uint64_t>(d.attachment_count));
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_local_draft_list_free(list);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeLocalDraftGet(
    JNIEnv* env, jclass, jlong handle, jstring draft_id_js
) {
    bm_client_t* cli = reinterpret_cast<bm_client_t*>(handle);
    if (!cli) return Utf8ToJStr(env, ErrorJson(BM_ERR_INVALID_ARG, nullptr, "Client not open"));
    std::string id = JStrToUtf8(env, draft_id_js);
    bm_local_draft_t* d = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_get(cli, id.c_str(), &d, &err);
    if (st != BM_OK || !d) {
        std::string res = ErrorJson(st, err, "Draft not found");
        bm_error_free(err);
        if (d) bm_local_draft_free(d);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,");
    jb.Key("draftId");   jb.Str(d->draft_id ? d->draft_id : ""); jb.Raw(",");
    jb.Key("accountId"); jb.Str(d->account_id ? d->account_id : ""); jb.Raw(",");
    jb.Key("to");        jb.Str(d->to ? d->to : ""); jb.Raw(",");
    jb.Key("subject");   jb.Str(d->subject ? d->subject : ""); jb.Raw(",");
    jb.Key("body");      jb.Str(d->body ? d->body : ""); jb.Raw(",");
    jb.Key("format");    jb.Str(d->format ? d->format : "markdown"); jb.Raw(",");
    jb.Key("inReplyTo"); jb.Str(d->in_reply_to ? d->in_reply_to : ""); jb.Raw(",");
    jb.Key("updatedMs"); jb.Int(d->updated_ms); jb.Raw(",");
    jb.Key("attachments"); jb.Raw("[");
    for (size_t i = 0; i < d->attachment_count; ++i) {
        if (i > 0) jb.Raw(",");
        const auto& a = d->attachments[i];
        jb.Raw("{");
        jb.Key("filename"); jb.Str(a.filename ? a.filename : "attachment.bin"); jb.Raw(",");
        jb.Key("mimeType"); jb.Str(a.mime_type ? a.mime_type : "application/octet-stream"); jb.Raw(",");
        jb.Key("base64");   jb.Str(Base64Encode(a.data, a.data_len));
        jb.Raw("}");
    }
    jb.Raw("]}");
    bm_local_draft_free(d);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeLocalDraftDelete(
    JNIEnv* env, jclass, jlong handle, jstring draft_id_js
) {
    bm_client_t* cli = reinterpret_cast<bm_client_t*>(handle);
    if (!cli) return Utf8ToJStr(env, ErrorJson(BM_ERR_INVALID_ARG, nullptr, "Client not open"));
    std::string id = JStrToUtf8(env, draft_id_js);
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_delete(cli, id.c_str(), &err);
    if (st != BM_OK) {
        std::string res = ErrorJson(st, err, "Failed to delete draft");
        bm_error_free(err);
        return Utf8ToJStr(env, res);
    }
    return Utf8ToJStr(env, "{\"ok\":true}");
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferLanStart(
    JNIEnv* env, jclass, jstring payload_js, jint ttl_seconds
) {
    std::string payload = JStrToUtf8(env, payload_js);
    bm_transfer_lan_t* handle = nullptr;
    char* uri = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_transfer_lan_start(
        payload.c_str(), payload.size(),
        static_cast<uint32_t>(ttl_seconds > 0 ? ttl_seconds : 120),
        &handle, &uri, &err);
    if (st != BM_OK || !handle || !uri) {
        std::string res = ErrorJson(st, err, "Failed to start LAN pairing");
        bm_error_free(err);
        if (uri) bm_string_free(uri);
        if (handle) bm_transfer_lan_stop(handle);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,");
    jb.Key("handle");  jb.Int(reinterpret_cast<int64_t>(handle)); jb.Raw(",");
    jb.Key("pairUri"); jb.Str(uri);
    jb.Raw("}");
    bm_string_free(uri);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jlong JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferLanStatus(
    JNIEnv*, jclass, jlong handle_val
) {
    if (handle_val == 0) return (3LL << 32);
    auto* h = reinterpret_cast<bm_transfer_lan_t*>(handle_val);
    uint32_t rem = 0;
    int st = static_cast<int>(bm_transfer_lan_status(h, &rem));
    return (static_cast<int64_t>(st) << 32) | static_cast<int64_t>(rem);
}

JNIEXPORT void JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferLanStop(
    JNIEnv*, jclass, jlong handle_val
) {
    if (handle_val != 0) {
        bm_transfer_lan_stop(reinterpret_cast<bm_transfer_lan_t*>(handle_val));
    }
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferLanFetch(
    JNIEnv* env, jclass, jstring uri_js, jint timeout_ms
) {
    std::string uri = JStrToUtf8(env, uri_js);
    char* json = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_transfer_lan_fetch(
        uri.c_str(), static_cast<uint32_t>(timeout_ms > 0 ? timeout_ms : 5000), &json, &err);
    if (st != BM_OK || !json) {
        std::string res = ErrorJson(st, err, "LAN pairing fetch failed");
        bm_error_free(err);
        if (json) bm_string_free(json);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,");
    jb.Key("payload"); jb.Str(json);
    jb.Raw("}");
    bm_string_free(json);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferOfflineEncode(
    JNIEnv* env, jclass, jstring payload_js, jstring pin_js, jint max_chunk_chars
) {
    std::string payload = JStrToUtf8(env, payload_js);
    std::string pin = JStrToUtf8(env, pin_js);
    char* frames = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_transfer_offline_encode(
        payload.c_str(), payload.size(),
        pin.empty() ? nullptr : pin.c_str(),
        static_cast<uint32_t>(max_chunk_chars > 0 ? max_chunk_chars : 440),
        &frames, &err);
    if (st != BM_OK || !frames) {
        std::string res = ErrorJson(st, err, "Offline QR encoding failed");
        bm_error_free(err);
        if (frames) bm_string_free(frames);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,");
    jb.Key("payload"); jb.Str(frames);
    jb.Raw("}");
    bm_string_free(frames);
    return Utf8ToJStr(env, jb.s);
}

JNIEXPORT jstring JNICALL Java_top_lincube_burnmail_core_BurnMailJni_nativeTransferOfflineDecode(
    JNIEnv* env, jclass, jstring frames_js, jstring pin_js
) {
    std::string frames = JStrToUtf8(env, frames_js);
    std::string pin = JStrToUtf8(env, pin_js);
    char* json = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_transfer_offline_decode(
        frames.c_str(),
        pin.empty() ? nullptr : pin.c_str(),
        &json, &err);
    if (st != BM_OK || !json) {
        std::string res = ErrorJson(st, err, "Offline QR decoding failed");
        bm_error_free(err);
        if (json) bm_string_free(json);
        return Utf8ToJStr(env, res);
    }
    JsonBuf jb;
    jb.Raw("{\"ok\":true,");
    jb.Key("payload"); jb.Str(json);
    jb.Raw("}");
    bm_string_free(json);
    return Utf8ToJStr(env, jb.s);
}

} // extern "C"
