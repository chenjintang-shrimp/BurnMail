#include "burnmail/config_transfer.h"
#include "core/error_util.hpp"

#include <curl/curl.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
static inline void CloseSocket(socket_t s) { if (s != INVALID_SOCKET) closesocket(s); }
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
static inline void CloseSocket(socket_t s) { if (s >= 0) ::close(s); }
#endif

namespace {

inline void SetTransferError(bm_error_t** out_error, bm_status_t code, std::string msg) {
    bm::set_out_error(out_error, bm::Error::make(code, std::move(msg)));
}

constexpr uint32_t kDefaultTtlSeconds    = 120;
constexpr uint32_t kDefaultMaxChunkChars = 440;
constexpr int      kPbkdf2Iterations     = 100000;

std::string Base64UrlEncode(const uint8_t* data, size_t len) {
    static constexpr char kAlpha[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((len * 4 + 2) / 3);
    size_t i = 0;
    while (i < len) {
        uint32_t b0 = data[i];
        bool has1 = (i + 1) < len;
        bool has2 = (i + 2) < len;
        uint32_t b1 = has1 ? data[i + 1] : 0;
        uint32_t b2 = has2 ? data[i + 2] : 0;
        out.push_back(kAlpha[(b0 >> 2) & 0x3F]);
        out.push_back(kAlpha[((b0 & 0x03) << 4) | ((b1 >> 4) & 0x0F)]);
        if (has1) out.push_back(kAlpha[((b1 & 0x0F) << 2) | ((b2 >> 6) & 0x03)]);
        if (has2) out.push_back(kAlpha[b2 & 0x3F]);
        i += 3;
    }
    return out;
}

std::vector<uint8_t> Base64UrlDecode(std::string_view input) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    std::string clean;
    clean.reserve(input.size());
    for (char c : input) {
        if (val(c) >= 0) clean.push_back(c);
    }
    std::vector<uint8_t> out;
    out.reserve((clean.size() * 3) / 4);
    size_t i = 0;
    while (i + 1 < clean.size()) {
        int a = val(clean[i]);
        int b = val(clean[i + 1]);
        int c = (i + 2 < clean.size()) ? val(clean[i + 2]) : -1;
        int d = (i + 3 < clean.size()) ? val(clean[i + 3]) : -1;
        if (a < 0 || b < 0) break;
        out.push_back(static_cast<uint8_t>((a << 2) | (b >> 4)));
        if (c >= 0) {
            out.push_back(static_cast<uint8_t>(((b & 0x0F) << 4) | (c >> 2)));
            if (d >= 0) out.push_back(static_cast<uint8_t>(((c & 0x03) << 6) | d));
        }
        i += 4;
    }
    return out;
}

std::string Sha256HexPrefix(std::string_view data, size_t hex_chars) {
    uint8_t digest[SHA256_DIGEST_LENGTH]{};
    SHA256(reinterpret_cast<const uint8_t*>(data.data()), data.size(), digest);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(hex_chars);
    for (size_t i = 0; i < SHA256_DIGEST_LENGTH && out.size() < hex_chars; ++i) {
        out.push_back(kHex[digest[i] >> 4]);
        if (out.size() < hex_chars) out.push_back(kHex[digest[i] & 0x0F]);
    }
    return out;
}

std::string PercentDecode(std::string_view text) {
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') {
            out.push_back(' ');
        } else if (text[i] == '%' && i + 2 < text.size()) {
            int hi = hex(text[i + 1]);
            int lo = hex(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            } else {
                out.push_back(text[i]);
            }
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::map<std::string, std::string> ParseQuery(std::string_view query) {
    std::map<std::string, std::string> params;
    size_t start = 0;
    while (start <= query.size()) {
        size_t amp = query.find('&', start);
        std::string_view pair = (amp == std::string_view::npos) ? query.substr(start) : query.substr(start, amp - start);
        if (!pair.empty()) {
            size_t eq = pair.find('=');
            std::string k = PercentDecode(eq == std::string_view::npos ? pair : pair.substr(0, eq));
            for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            std::string v = (eq == std::string_view::npos) ? std::string{} : PercentDecode(pair.substr(eq + 1));
            if (!k.empty()) params[std::move(k)] = std::move(v);
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }
    return params;
}

bool Aes256GcmEncrypt(
    const uint8_t key[32],
    const uint8_t nonce[12],
    const uint8_t* aad, size_t aad_len,
    const uint8_t* plain, size_t plain_len,
    std::vector<uint8_t>& out_cipher,
    uint8_t out_tag[16])
{
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = false;
    do {
        if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) != 1) break;
        if (EVP_EncryptInit_ex(ctx, nullptr, nullptr, key, nonce) != 1) break;
        int len = 0;
        if (aad && aad_len > 0) {
            if (EVP_EncryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aad_len)) != 1) break;
        }
        out_cipher.resize(plain_len);
        int out_len = 0;
        if (plain_len > 0) {
            if (EVP_EncryptUpdate(ctx, out_cipher.data(), &out_len, plain, static_cast<int>(plain_len)) != 1) break;
        }
        int final_len = 0;
        if (EVP_EncryptFinal_ex(ctx, out_cipher.data() + out_len, &final_len) != 1) break;
        out_cipher.resize(static_cast<size_t>(out_len + final_len));
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, out_tag) != 1) break;
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool Aes256GcmDecrypt(
    const uint8_t key[32],
    const uint8_t nonce[12],
    const uint8_t* aad, size_t aad_len,
    const uint8_t* cipher, size_t cipher_len,
    const uint8_t tag[16],
    std::vector<uint8_t>& out_plain)
{
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = false;
    do {
        if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) != 1) break;
        if (EVP_DecryptInit_ex(ctx, nullptr, nullptr, key, nonce) != 1) break;
        int len = 0;
        if (aad && aad_len > 0) {
            if (EVP_DecryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aad_len)) != 1) break;
        }
        out_plain.resize(cipher_len);
        int out_len = 0;
        if (cipher_len > 0) {
            if (EVP_DecryptUpdate(ctx, out_plain.data(), &out_len, cipher, static_cast<int>(cipher_len)) != 1) break;
        }
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, const_cast<uint8_t*>(tag)) != 1) break;
        int final_len = 0;
        if (EVP_DecryptFinal_ex(ctx, out_plain.data() + out_len, &final_len) != 1) break;
        out_plain.resize(static_cast<size_t>(out_len + final_len));
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool IsPrivateLanIpv4(uint32_t ip_host_order) {
    uint8_t a = static_cast<uint8_t>((ip_host_order >> 24) & 0xFF);
    uint8_t b = static_cast<uint8_t>((ip_host_order >> 16) & 0xFF);
    if (a == 192 && b == 168) return true;
    if (a == 10) return true;
    if (a == 172 && b >= 16 && b <= 31) return true;
    return false;
}

std::vector<std::string> DiscoverLanIpv4Addresses() {
    std::vector<std::string> preferred;
    std::vector<std::string> others;
    auto push_unique = [](std::vector<std::string>& vec, const std::string& ip) {
        if (std::find(vec.begin(), vec.end(), ip) == vec.end()) vec.push_back(ip);
    };

    // 1. UDP routing-table probe (connects to 8.8.8.8:53 without sending packets) to find primary outbound LAN IP
    {
        socket_t probe = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (probe != kInvalidSocket) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port   = htons(53);
            inet_pton(AF_INET, "8.8.8.8", &dst.sin_addr);
            if (::connect(probe, reinterpret_cast<sockaddr*>(&dst), sizeof(dst)) == 0) {
                sockaddr_in local{};
                socklen_t len = sizeof(local);
                if (::getsockname(probe, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
                    uint32_t h = ntohl(local.sin_addr.s_addr);
                    uint8_t a = static_cast<uint8_t>((h >> 24) & 0xFF);
                    char buf[INET_ADDRSTRLEN]{};
                    if (a != 127 && a != 0 && inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf))) {
                        push_unique(preferred, buf);
                    }
                }
            }
            CloseSocket(probe);
        }
    }

    // 2. Enumerate host interface IPv4s as backup candidates
#ifdef _WIN32
    char hostname[256]{};
    if (::gethostname(hostname, sizeof(hostname)) == 0) {
        addrinfo hints{};
        hints.ai_family   = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if (::getaddrinfo(hostname, nullptr, &hints, &res) == 0 && res) {
            for (addrinfo* p = res; p; p = p->ai_next) {
                auto* sin = reinterpret_cast<sockaddr_in*>(p->ai_addr);
                uint32_t h = ntohl(sin->sin_addr.s_addr);
                uint8_t a = static_cast<uint8_t>((h >> 24) & 0xFF);
                uint8_t b = static_cast<uint8_t>((h >> 16) & 0xFF);
                if (a == 127 || a == 0 || (a == 169 && b == 254)) continue;
                char buf[INET_ADDRSTRLEN]{};
                if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                    if (IsPrivateLanIpv4(h)) push_unique(preferred, buf);
                    else push_unique(others, buf);
                }
            }
            ::freeaddrinfo(res);
        }
    }
#else
    ifaddrs* ifa_list = nullptr;
    if (::getifaddrs(&ifa_list) == 0 && ifa_list) {
        for (ifaddrs* ifa = ifa_list; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ifa->ifa_addr);
            uint32_t h = ntohl(sin->sin_addr.s_addr);
            uint8_t a = static_cast<uint8_t>((h >> 24) & 0xFF);
            uint8_t b = static_cast<uint8_t>((h >> 16) & 0xFF);
            if (a == 127 || a == 0 || (a == 169 && b == 254)) continue;
            char buf[INET_ADDRSTRLEN]{};
            if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                if (IsPrivateLanIpv4(h)) push_unique(preferred, buf);
                else push_unique(others, buf);
            }
        }
        ::freeifaddrs(ifa_list);
    }
#endif

    std::vector<std::string> result = preferred;
    for (const auto& ip : others) push_unique(result, ip);
    if (result.size() > 3) result.resize(3);
    if (result.empty()) result.push_back("127.0.0.1");
    return result;
}

void EnsureSocketsInit() {
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, []() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    });
#endif
}

size_t CurlWriteToVec(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* vec = static_cast<std::vector<uint8_t>*>(userdata);
    size_t total = size * nmemb;
    // Cap transfer at 4 MiB to protect memory
    if (vec->size() + total > 4 * 1024 * 1024) return 0;
    vec->insert(vec->end(), reinterpret_cast<uint8_t*>(ptr), reinterpret_cast<uint8_t*>(ptr) + total);
    return total;
}

} // namespace

struct bm_transfer_lan {
    socket_t                             listen_sock = kInvalidSocket;
    std::string                          sid;
    std::vector<uint8_t>                 envelope; // BM2E || nonce(12) || cipher || tag(16)
    std::chrono::steady_clock::time_point expires_at;
    std::atomic<int>                     state{BM_TRANSFER_LAN_WAITING};
    std::atomic<bool>                    stop_requested{false};
    std::thread                          worker;
    std::mutex                           mu;

    void WipeSecretsLocked() {
        if (!envelope.empty()) {
            OPENSSL_cleanse(envelope.data(), envelope.size());
            envelope.clear();
        }
        if (!sid.empty()) {
            OPENSSL_cleanse(sid.data(), sid.size());
            sid.clear();
        }
    }

    void Run() {
        while (!stop_requested.load()) {
            auto now = std::chrono::steady_clock::now();
            if (now >= expires_at) {
                state.store(BM_TRANSFER_LAN_EXPIRED);
                break;
            }
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(listen_sock, &rfds);
            timeval tv{};
            tv.tv_sec  = 0;
            tv.tv_usec = 200000; // 200ms poll interval
            int sel = ::select(static_cast<int>(listen_sock) + 1, &rfds, nullptr, nullptr, &tv);
            if (sel <= 0) continue;

            sockaddr_in peer{};
            socklen_t peer_len = sizeof(peer);
            socket_t client = ::accept(listen_sock, reinterpret_cast<sockaddr*>(&peer), &peer_len);
            if (client == kInvalidSocket) continue;

            // Read HTTP request line (timeout 3s)
#ifdef _WIN32
            DWORD rto = 3000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&rto), sizeof(rto));
#else
            timeval rto{3, 0};
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &rto, sizeof(rto));
#endif
            char req_buf[1024]{};
            int n = ::recv(client, req_buf, static_cast<int>(sizeof(req_buf) - 1), 0);
            std::string req(n > 0 ? req_buf : "", n > 0 ? static_cast<size_t>(n) : 0);

            std::string expected_prefix = "GET /pair/" + sid + " ";
            bool matched = (req.rfind(expected_prefix, 0) == 0);

            if (matched) {
                std::vector<uint8_t> body_copy;
                {
                    std::lock_guard<std::mutex> lk(mu);
                    body_copy = envelope;
                    WipeSecretsLocked();
                }
                std::string hdr =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Cache-Control: no-store\r\n"
                    "Connection: close\r\n"
                    "Content-Length: " + std::to_string(body_copy.size()) + "\r\n\r\n";
                ::send(client, hdr.data(), static_cast<int>(hdr.size()), 0);
                size_t sent = 0;
                while (sent < body_copy.size()) {
                    int w = ::send(client,
                        reinterpret_cast<const char*>(body_copy.data() + sent),
                        static_cast<int>(body_copy.size() - sent), 0);
                    if (w <= 0) break;
                    sent += static_cast<size_t>(w);
                }
                OPENSSL_cleanse(body_copy.data(), body_copy.size());
                CloseSocket(client);
                state.store(BM_TRANSFER_LAN_DELIVERED);
                break;
            } else {
                const char* resp =
                    "HTTP/1.1 404 Not Found\r\n"
                    "Content-Length: 0\r\n"
                    "Connection: close\r\n\r\n";
                ::send(client, resp, static_cast<int>(std::strlen(resp)), 0);
                CloseSocket(client);
            }
        }

        std::lock_guard<std::mutex> lk(mu);
        WipeSecretsLocked();
        CloseSocket(listen_sock);
        listen_sock = kInvalidSocket;
    }
};

extern "C" {

bm_status_t BURNMAIL_CALL bm_transfer_lan_start(
    const char         *payload_json,
    size_t              payload_len,
    uint32_t            ttl_seconds,
    bm_transfer_lan_t **out_handle,
    char              **out_pair_uri,
    bm_error_t        **out_error)
{
    if (!payload_json || !out_handle || !out_pair_uri) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid arguments to bm_transfer_lan_start");
        return BM_ERR_INVALID_ARG;
    }
    if (payload_len == 0) payload_len = std::strlen(payload_json);
    if (ttl_seconds == 0) ttl_seconds = kDefaultTtlSeconds;

    EnsureSocketsInit();

    uint8_t sid_raw[16]{};
    uint8_t key[32]{};
    uint8_t nonce[12]{};
    if (RAND_bytes(sid_raw, sizeof(sid_raw)) != 1 ||
        RAND_bytes(key, sizeof(key)) != 1 ||
        RAND_bytes(nonce, sizeof(nonce)) != 1) {
        SetTransferError(out_error, BM_ERR_INTERNAL, "CSPRNG failure generating pairing key");
        return BM_ERR_INTERNAL;
    }

    std::string sid = Base64UrlEncode(sid_raw, sizeof(sid_raw));
    std::string key_b64 = Base64UrlEncode(key, sizeof(key));

    std::vector<uint8_t> cipher;
    uint8_t tag[16]{};
    bool enc_ok = Aes256GcmEncrypt(
        key, nonce,
        reinterpret_cast<const uint8_t*>(sid.data()), sid.size(),
        reinterpret_cast<const uint8_t*>(payload_json), payload_len,
        cipher, tag);
    OPENSSL_cleanse(key, sizeof(key));
    if (!enc_ok) {
        SetTransferError(out_error, BM_ERR_INTERNAL, "AES-256-GCM encryption failed");
        return BM_ERR_INTERNAL;
    }

    socket_t sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock == kInvalidSocket) {
        SetTransferError(out_error, BM_ERR_NETWORK, "Failed to create pairing socket");
        return BM_ERR_NETWORK;
    }
    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = 0; // Ephemeral port
    if (::bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(sock, 4) != 0) {
        CloseSocket(sock);
        SetTransferError(out_error, BM_ERR_NETWORK, "Failed to bind ephemeral LAN pairing port");
        return BM_ERR_NETWORK;
    }

    sockaddr_in bound{};
    socklen_t bound_len = sizeof(bound);
    if (::getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &bound_len) != 0) {
        CloseSocket(sock);
        SetTransferError(out_error, BM_ERR_NETWORK, "Failed to query bound pairing port");
        return BM_ERR_NETWORK;
    }
    uint16_t port = ntohs(bound.sin_port);

    auto ips = DiscoverLanIpv4Addresses();
    std::string hosts_csv;
    for (size_t i = 0; i < ips.size(); ++i) {
        if (i > 0) hosts_csv += ",";
        hosts_csv += ips[i];
    }

    auto* h = new bm_transfer_lan();
    h->listen_sock = sock;
    h->sid         = sid;
    h->expires_at  = std::chrono::steady_clock::now() + std::chrono::seconds(ttl_seconds);
    h->envelope.reserve(4 + 12 + cipher.size() + 16);
    h->envelope.insert(h->envelope.end(), {'B', 'M', '2', 'E'});
    h->envelope.insert(h->envelope.end(), nonce, nonce + 12);
    h->envelope.insert(h->envelope.end(), cipher.begin(), cipher.end());
    h->envelope.insert(h->envelope.end(), tag, tag + 16);
    h->worker = std::thread([h]() { h->Run(); });

    std::string uri = "burnmail://pair?v=2&h=" + hosts_csv +
                      "&p=" + std::to_string(port) +
                      "&s=" + sid +
                      "&k=" + key_b64;
    OPENSSL_cleanse(key_b64.data(), key_b64.size());

    *out_handle   = h;
    *out_pair_uri = bm::dup_cstr(uri);
    return BM_OK;
}

bm_transfer_lan_state_t BURNMAIL_CALL bm_transfer_lan_status(
    bm_transfer_lan_t *handle,
    uint32_t          *out_remaining_seconds)
{
    if (!handle) {
        if (out_remaining_seconds) *out_remaining_seconds = 0;
        return BM_TRANSFER_LAN_STOPPED;
    }
    int st = handle->state.load();
    if (out_remaining_seconds) {
        if (st == BM_TRANSFER_LAN_WAITING) {
            auto now = std::chrono::steady_clock::now();
            if (now < handle->expires_at) {
                auto rem = std::chrono::duration_cast<std::chrono::seconds>(handle->expires_at - now).count();
                *out_remaining_seconds = static_cast<uint32_t>(rem > 0 ? rem : 0);
            } else {
                *out_remaining_seconds = 0;
            }
        } else {
            *out_remaining_seconds = 0;
        }
    }
    return static_cast<bm_transfer_lan_state_t>(st);
}

void BURNMAIL_CALL bm_transfer_lan_stop(bm_transfer_lan_t *handle) {
    if (!handle) return;
    handle->stop_requested.store(true);
    if (handle->state.load() == BM_TRANSFER_LAN_WAITING) {
        handle->state.store(BM_TRANSFER_LAN_STOPPED);
    }
    if (handle->worker.joinable()) {
        handle->worker.join();
    }
    {
        std::lock_guard<std::mutex> lk(handle->mu);
        handle->WipeSecretsLocked();
        CloseSocket(handle->listen_sock);
        handle->listen_sock = kInvalidSocket;
    }
    delete handle;
}

bm_status_t BURNMAIL_CALL bm_transfer_lan_fetch(
    const char  *pair_uri,
    uint32_t     timeout_ms,
    char       **out_payload_json,
    bm_error_t **out_error)
{
    if (!pair_uri || !out_payload_json) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid arguments to bm_transfer_lan_fetch");
        return BM_ERR_INVALID_ARG;
    }
    if (timeout_ms == 0) timeout_ms = 5000;

    std::string_view raw(pair_uri);
    const std::string_view pref = "burnmail://pair?";
    if (raw.size() <= pref.size()) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Expected burnmail://pair?... URI");
        return BM_ERR_INVALID_ARG;
    }
    size_t qpos = raw.find('?');
    auto params = ParseQuery(qpos == std::string_view::npos ? std::string_view{} : raw.substr(qpos + 1));

    std::string hosts_csv = params["h"];
    std::string port_str  = params["p"];
    std::string sid       = params["s"];
    std::string key_b64   = params["k"];
    if (hosts_csv.empty() || port_str.empty() || sid.empty() || key_b64.empty()) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Missing h, p, s, or k parameters in pairing URI");
        return BM_ERR_INVALID_ARG;
    }
    auto key_vec = Base64UrlDecode(key_b64);
    if (key_vec.size() != 32) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid AES-256 key in pairing URI");
        return BM_ERR_INVALID_ARG;
    }

    // Split comma-separated candidate hosts
    std::vector<std::string> hosts;
    size_t pos = 0;
    while (pos <= hosts_csv.size()) {
        size_t comma = hosts_csv.find(',', pos);
        std::string h = (comma == std::string::npos) ? hosts_csv.substr(pos) : hosts_csv.substr(pos, comma - pos);
        if (!h.empty()) hosts.push_back(h);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }

    std::vector<uint8_t> body;
    long last_http_code = 0;
    std::string last_err;

    for (const auto& host : hosts) {
        body.clear();
        std::string url = "http://" + host + ":" + port_str + "/pair/" + sid;
        CURL* curl = curl_easy_init();
        if (!curl) continue;
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_PROXY, ""); // Always direct LAN, bypass HTTP proxy!
        curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(timeout_ms));
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(timeout_ms));
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteToVec);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
        CURLcode rc = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &last_http_code);
        if (rc != CURLE_OK) last_err = curl_easy_strerror(rc);
        curl_easy_cleanup(curl);

        if (rc == CURLE_OK && last_http_code == 200 && body.size() >= 32) {
            break;
        }
        body.clear();
    }

    if (body.size() < 32) {
        OPENSSL_cleanse(key_vec.data(), key_vec.size());
        std::string msg = (last_http_code == 404)
            ? "Pairing session expired or already used (one-time QR burned)."
            : ("Could not reach LAN pairing host (" + (last_err.empty() ? "timeout" : last_err) + ")");
        SetTransferError(out_error, BM_ERR_NETWORK, msg);
        return BM_ERR_NETWORK;
    }

    if (std::memcmp(body.data(), "BM2E", 4) != 0) {
        OPENSSL_cleanse(key_vec.data(), key_vec.size());
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Unrecognized encrypted pairing envelope");
        return BM_ERR_INVALID_ARG;
    }

    const uint8_t* nonce  = body.data() + 4;
    const uint8_t* cipher = body.data() + 16;
    size_t cipher_len     = body.size() - 32;
    const uint8_t* tag    = body.data() + body.size() - 16;

    std::vector<uint8_t> plain;
    bool dec_ok = Aes256GcmDecrypt(
        key_vec.data(), nonce,
        reinterpret_cast<const uint8_t*>(sid.data()), sid.size(),
        cipher, cipher_len, tag, plain);
    OPENSSL_cleanse(key_vec.data(), key_vec.size());

    if (!dec_ok) {
        SetTransferError(out_error, BM_ERR_AUTH_FAILED, "AES-256-GCM authentication tag verification failed");
        return BM_ERR_AUTH_FAILED;
    }

    std::string json(reinterpret_cast<const char*>(plain.data()), plain.size());
    if (!plain.empty()) OPENSSL_cleanse(plain.data(), plain.size());
    *out_payload_json = bm::dup_cstr(json);
    return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_transfer_offline_encode(
    const char  *payload_json,
    size_t       payload_len,
    const char  *optional_pin,
    uint32_t     max_chunk_chars,
    char       **out_frames_newline,
    bm_error_t **out_error)
{
    if (!payload_json || !out_frames_newline) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid arguments to bm_transfer_offline_encode");
        return BM_ERR_INVALID_ARG;
    }
    if (payload_len == 0) payload_len = std::strlen(payload_json);
    if (max_chunk_chars < 120) max_chunk_chars = kDefaultMaxChunkChars;

    bool encrypted = (optional_pin != nullptr && optional_pin[0] != '\0');
    std::vector<uint8_t> blob;

    if (encrypted) {
        uint8_t salt[16]{};
        uint8_t nonce[12]{};
        uint8_t key[32]{};
        if (RAND_bytes(salt, sizeof(salt)) != 1 || RAND_bytes(nonce, sizeof(nonce)) != 1) {
            SetTransferError(out_error, BM_ERR_INTERNAL, "CSPRNG failure");
            return BM_ERR_INTERNAL;
        }
        if (PKCS5_PBKDF2_HMAC(optional_pin, static_cast<int>(std::strlen(optional_pin)),
                              salt, sizeof(salt), kPbkdf2Iterations, EVP_sha256(),
                              sizeof(key), key) != 1) {
            SetTransferError(out_error, BM_ERR_INTERNAL, "PBKDF2 key derivation failed");
            return BM_ERR_INTERNAL;
        }
        std::vector<uint8_t> cipher;
        uint8_t tag[16]{};
        bool ok = Aes256GcmEncrypt(
            key, nonce,
            reinterpret_cast<const uint8_t*>("BM2P"), 4,
            reinterpret_cast<const uint8_t*>(payload_json), payload_len,
            cipher, tag);
        OPENSSL_cleanse(key, sizeof(key));
        if (!ok) {
            SetTransferError(out_error, BM_ERR_INTERNAL, "AES-256-GCM encryption failed");
            return BM_ERR_INTERNAL;
        }
        blob.reserve(4 + 16 + 12 + cipher.size() + 16);
        blob.insert(blob.end(), {'B', 'M', '2', 'P'});
        blob.insert(blob.end(), salt, salt + 16);
        blob.insert(blob.end(), nonce, nonce + 12);
        blob.insert(blob.end(), cipher.begin(), cipher.end());
        blob.insert(blob.end(), tag, tag + 16);
    } else {
        blob.assign(reinterpret_cast<const uint8_t*>(payload_json),
                    reinterpret_cast<const uint8_t*>(payload_json) + payload_len);
    }

    std::string b64 = Base64UrlEncode(blob.data(), blob.size());
    std::string chk = Sha256HexPrefix(b64, 8);

    std::string out;
    if (b64.size() <= max_chunk_chars) {
        out = "burnmail://import?v=2&e=" + std::string(encrypted ? "1" : "0") +
              "&h=" + chk + "&d=" + b64;
    } else {
        uint8_t tid_raw[4]{};
        RAND_bytes(tid_raw, sizeof(tid_raw));
        std::string tid = Base64UrlEncode(tid_raw, sizeof(tid_raw));
        size_t total = (b64.size() + max_chunk_chars - 1) / max_chunk_chars;
        for (size_t idx = 0; idx < total; ++idx) {
            if (idx > 0) out.push_back('\n');
            size_t off = idx * max_chunk_chars;
            size_t len = std::min<size_t>(max_chunk_chars, b64.size() - off);
            out += "burnmail://import?v=2&tid=" + tid +
                   "&i=" + std::to_string(idx + 1) +
                   "&n=" + std::to_string(total) +
                   "&e=" + std::string(encrypted ? "1" : "0") +
                   "&h=" + chk +
                   "&d=" + b64.substr(off, len);
        }
    }

    *out_frames_newline = bm::dup_cstr(out);
    return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_transfer_offline_decode(
    const char  *frames_newline,
    const char  *optional_pin,
    char       **out_payload_json,
    bm_error_t **out_error)
{
    if (!frames_newline || !out_payload_json) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid arguments to bm_transfer_offline_decode");
        return BM_ERR_INVALID_ARG;
    }

    std::istringstream iss(frames_newline);
    std::string line;
    std::map<int, std::string> chunks;
    int expected_n = 1;
    bool encrypted = false;
    std::string expected_hash;
    std::string expected_tid;

    while (std::getline(iss, line)) {
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        size_t lead = 0;
        while (lead < line.size() && std::isspace(static_cast<unsigned char>(line[lead]))) ++lead;
        if (lead > 0) line.erase(0, lead);
        if (line.empty()) continue;

        size_t qpos = line.find('?');
        if (qpos == std::string::npos) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Malformed burnmail://import frame");
            return BM_ERR_INVALID_ARG;
        }
        auto params = ParseQuery(std::string_view(line).substr(qpos + 1));
        std::string d = params["d"];
        if (d.empty()) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Missing ?d= payload in frame");
            return BM_ERR_INVALID_ARG;
        }
        int idx = params.count("i") ? std::atoi(params["i"].c_str()) : 1;
        int n   = params.count("n") ? std::atoi(params["n"].c_str()) : 1;
        if (idx < 1 || n < 1 || idx > n) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid chunk index/count");
            return BM_ERR_INVALID_ARG;
        }
        if (params["e"] == "1" || params["e"] == "true") encrypted = true;
        if (expected_hash.empty() && !params["h"].empty()) expected_hash = params["h"];
        if (expected_tid.empty() && !params["tid"].empty()) expected_tid = params["tid"];
        if (!params["tid"].empty() && !expected_tid.empty() && params["tid"] != expected_tid) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Mixed frames from different transfer IDs");
            return BM_ERR_INVALID_ARG;
        }
        expected_n = n;
        chunks[idx] = std::move(d);
    }

    if (static_cast<int>(chunks.size()) != expected_n) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG,
            "Incomplete multi-part QR transfer (" + std::to_string(chunks.size()) + "/" + std::to_string(expected_n) + " frames)");
        return BM_ERR_INVALID_ARG;
    }

    std::string combined;
    for (int i = 1; i <= expected_n; ++i) {
        auto it = chunks.find(i);
        if (it == chunks.end()) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Missing QR frame #" + std::to_string(i));
            return BM_ERR_INVALID_ARG;
        }
        combined += it->second;
    }

    if (!expected_hash.empty()) {
        std::string actual_hash = Sha256HexPrefix(combined, expected_hash.size());
        if (actual_hash != expected_hash) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "SHA-256 checksum mismatch across reassembled QR frames");
            return BM_ERR_INVALID_ARG;
        }
    }

    auto blob = Base64UrlDecode(combined);
    if (blob.empty()) {
        SetTransferError(out_error, BM_ERR_INVALID_ARG, "Failed to decode Base64URL payload");
        return BM_ERR_INVALID_ARG;
    }

    if (encrypted) {
        if (!optional_pin || optional_pin[0] == '\0') {
            SetTransferError(out_error, BM_ERR_AUTH_FAILED, "This encrypted backup requires a PIN to unlock");
            return BM_ERR_AUTH_FAILED;
        }
        if (blob.size() < 48 || std::memcmp(blob.data(), "BM2P", 4) != 0) {
            SetTransferError(out_error, BM_ERR_INVALID_ARG, "Invalid PIN-encrypted envelope");
            return BM_ERR_INVALID_ARG;
        }
        const uint8_t* salt   = blob.data() + 4;
        const uint8_t* nonce  = blob.data() + 20;
        const uint8_t* cipher = blob.data() + 32;
        size_t cipher_len     = blob.size() - 48;
        const uint8_t* tag    = blob.data() + blob.size() - 16;

        uint8_t key[32]{};
        if (PKCS5_PBKDF2_HMAC(optional_pin, static_cast<int>(std::strlen(optional_pin)),
                              salt, 16, kPbkdf2Iterations, EVP_sha256(),
                              sizeof(key), key) != 1) {
            SetTransferError(out_error, BM_ERR_INTERNAL, "PBKDF2 failure");
            return BM_ERR_INTERNAL;
        }
        std::vector<uint8_t> plain;
        bool ok = Aes256GcmDecrypt(
            key, nonce,
            reinterpret_cast<const uint8_t*>("BM2P"), 4,
            cipher, cipher_len, tag, plain);
        OPENSSL_cleanse(key, sizeof(key));
        if (!ok) {
            SetTransferError(out_error, BM_ERR_AUTH_FAILED, "Wrong PIN or corrupted encrypted QR payload");
            return BM_ERR_AUTH_FAILED;
        }
        std::string json(reinterpret_cast<const char*>(plain.data()), plain.size());
        if (!plain.empty()) OPENSSL_cleanse(plain.data(), plain.size());
        *out_payload_json = bm::dup_cstr(json);
        return BM_OK;
    }

    std::string json(reinterpret_cast<const char*>(blob.data()), blob.size());
    *out_payload_json = bm::dup_cstr(json);
    return BM_OK;
}

} // extern "C"
