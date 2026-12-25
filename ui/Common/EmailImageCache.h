#pragma once

#include <burnmail/burnmail.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace BurnMail::UiCommon {

namespace image_detail {

inline bool StartsWithCI(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        unsigned char a = static_cast<unsigned char>(s[i]);
        unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

inline std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

inline std::string TrimSpaces(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

inline std::vector<uint8_t> DecodeBase64(std::string_view b64) {
    static constexpr int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,62,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,63,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((b64.size() * 3) / 4);
    int val = 0, valb = -8;
    for (unsigned char c : b64) {
        if (c == '=') break;
        int8_t d = kDec[c];
        if (d < 0) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

} // namespace image_detail

inline std::string NormalizeCidKey(std::string_view raw) {
    std::string s = image_detail::TrimSpaces(raw);
    if (image_detail::StartsWithCI(s, "cid:")) {
        s = s.substr(4);
    }
    if (s.size() >= 2 && s.front() == '<' && s.back() == '>') {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

inline std::string ResolveRemoteImageUrl(std::string_view src_raw, std::string_view baseurl_raw = {}) {
    std::string src = image_detail::TrimSpaces(src_raw);
    if (src.empty()) return {};
    if (image_detail::StartsWithCI(src, "http://") || image_detail::StartsWithCI(src, "https://")) {
        return src;
    }
    if (src.size() > 2 && src[0] == '/' && src[1] == '/') {
        return "https:" + src;
    }
    if (!baseurl_raw.empty() &&
        (image_detail::StartsWithCI(baseurl_raw, "http://") || image_detail::StartsWithCI(baseurl_raw, "https://"))) {
        if (image_detail::StartsWithCI(src, "cid:") || image_detail::StartsWithCI(src, "data:")) {
            return {};
        }
        std::string base(baseurl_raw);
        if (src.front() == '/') {
            size_t scheme_end = base.find("://");
            if (scheme_end != std::string::npos) {
                size_t host_end = base.find('/', scheme_end + 3);
                std::string origin = (host_end == std::string::npos) ? base : base.substr(0, host_end);
                return origin + src;
            }
        } else {
            size_t last_slash = base.rfind('/');
            if (last_slash != std::string::npos && last_slash > base.find("://") + 2) {
                return base.substr(0, last_slash + 1) + src;
            }
            return base + "/" + src;
        }
    }
    return {};
}

inline bool DecodeDataUriImage(std::string_view src, std::vector<uint8_t>& out_bytes) {
    if (!image_detail::StartsWithCI(src, "data:image/")) return false;
    size_t comma = src.find(',');
    if (comma == std::string_view::npos) return false;
    std::string_view header = src.substr(0, comma);
    std::string header_low = image_detail::ToLowerAscii(header);
    if (header_low.find(";base64") == std::string::npos) return false;
    out_bytes = image_detail::DecodeBase64(src.substr(comma + 1));
    return !out_bytes.empty();
}

// Universal raster image dimension parser: PNG, JPEG, GIF, WebP (VP8/VP8L/VP8X), BMP.
inline bool ParseImageDims(const uint8_t* data, size_t len, uint32_t& out_w, uint32_t& out_h) {
    out_w = 0;
    out_h = 0;
    if (!data || len < 10) return false;

    auto be16 = [&](size_t o) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(data[o]) << 8) | data[o + 1]);
    };
    auto le16 = [&](size_t o) -> uint16_t {
        return static_cast<uint16_t>(data[o] | (static_cast<uint16_t>(data[o + 1]) << 8));
    };
    auto be32 = [&](size_t o) -> uint32_t {
        return (static_cast<uint32_t>(data[o]) << 24) |
               (static_cast<uint32_t>(data[o + 1]) << 16) |
               (static_cast<uint32_t>(data[o + 2]) << 8) |
               static_cast<uint32_t>(data[o + 3]);
    };
    auto le32 = [&](size_t o) -> uint32_t {
        return static_cast<uint32_t>(data[o]) |
               (static_cast<uint32_t>(data[o + 1]) << 8) |
               (static_cast<uint32_t>(data[o + 2]) << 16) |
               (static_cast<uint32_t>(data[o + 3]) << 24);
    };

    // 1. PNG
    static constexpr uint8_t kPngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (len >= 24 && std::memcmp(data, kPngSig, 8) == 0) {
        out_w = be32(16);
        out_h = be32(20);
        return out_w > 0 && out_h > 0;
    }

    // 2. GIF87a / GIF89a
    if (len >= 10 && (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0)) {
        out_w = le16(6);
        out_h = le16(8);
        return out_w > 0 && out_h > 0;
    }

    // 3. BMP
    if (len >= 26 && data[0] == 'B' && data[1] == 'M') {
        uint32_t dib = le32(14);
        if (dib >= 40) {
            int32_t w = static_cast<int32_t>(le32(18));
            int32_t h = static_cast<int32_t>(le32(22));
            if (w > 0 && h != 0) {
                out_w = static_cast<uint32_t>(w);
                out_h = static_cast<uint32_t>(h < 0 ? -h : h);
                return true;
            }
        }
    }

    // 4. WebP (RIFF....WEBP)
    if (len >= 30 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0) {
        if (std::memcmp(data + 12, "VP8X", 4) == 0 && len >= 30) {
            out_w = 1u + (static_cast<uint32_t>(data[24]) | (static_cast<uint32_t>(data[25]) << 8) | (static_cast<uint32_t>(data[26]) << 16));
            out_h = 1u + (static_cast<uint32_t>(data[27]) | (static_cast<uint32_t>(data[28]) << 8) | (static_cast<uint32_t>(data[29]) << 16));
            return out_w > 0 && out_h > 0;
        }
        if (std::memcmp(data + 12, "VP8 ", 4) == 0 && len >= 30 &&
            data[23] == 0x9D && data[24] == 0x01 && data[25] == 0x2A) {
            out_w = le16(26) & 0x3FFFu;
            out_h = le16(28) & 0x3FFFu;
            return out_w > 0 && out_h > 0;
        }
        if (std::memcmp(data + 12, "VP8L", 4) == 0 && len >= 25 && data[20] == 0x2F) {
            uint32_t bits = le32(21);
            out_w = (bits & 0x3FFFu) + 1u;
            out_h = ((bits >> 14) & 0x3FFFu) + 1u;
            return out_w > 0 && out_h > 0;
        }
    }

    // 5. JPEG (SOF0..SOF15)
    if (len >= 4 && data[0] == 0xFF && data[1] == 0xD8) {
        size_t pos = 2;
        while (pos + 4 <= len) {
            while (pos < len && data[pos] != 0xFF) ++pos;
            while (pos < len && data[pos] == 0xFF) ++pos;
            if (pos >= len) break;
            uint8_t marker = data[pos++];
            if (marker == 0xD9 || marker == 0xDA) break; // EOI / SOS
            if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
            if (pos + 2 > len) break;
            uint16_t seg_len = be16(pos);
            if (seg_len < 2 || pos + seg_len > len) break;
            bool is_sof = (marker >= 0xC0 && marker <= 0xCF) &&
                          marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
            if (is_sof && seg_len >= 7 && pos + 7 <= len) {
                out_h = be16(pos + 3);
                out_w = be16(pos + 5);
                return out_w > 0 && out_h > 0;
            }
            pos += seg_len;
        }
    }

    return false;
}

class EmailImageCache {
public:
    using BytesPtr = std::shared_ptr<const std::vector<uint8_t>>;

    static EmailImageCache& Instance() {
        static EmailImageCache inst;
        return inst;
    }

    BytesPtr Get(const std::string& url) const {
        if (url.empty()) return nullptr;
        std::lock_guard<std::mutex> lock(mu_);
        auto it = cache_.find(url);
        return (it != cache_.end()) ? it->second : nullptr;
    }

    void Put(const std::string& url, std::vector<uint8_t> bytes) {
        if (url.empty() || bytes.empty()) return;
        std::lock_guard<std::mutex> lock(mu_);
        InsertLocked(url, std::make_shared<const std::vector<uint8_t>>(std::move(bytes)));
    }

    // Queues an async HTTP(S) download via burnmail_core's bm_http_fetch_url (with system proxy).
    // Invokes on_ready() from a background thread once the image bytes are cached.
    void RequestRemote(const std::string& url, bool direct_proxy, std::function<void()> on_ready) {
        if (url.empty()) return;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (cache_.count(url) || failed_.count(url)) return;
            auto it = in_flight_.find(url);
            if (it != in_flight_.end()) {
                if (on_ready) it->second.push_back(std::move(on_ready));
                return;
            }
            auto& waiters = in_flight_[url];
            if (on_ready) waiters.push_back(std::move(on_ready));
            pending_jobs_.push_back({ url, direct_proxy });
            EnsureWorkersLocked();
        }
        cv_.notify_one();
    }

    // Convenience resolver for cid:, data:image/*;base64, and cached remote http(s):// URLs.
    BytesPtr Resolve(
        const std::string& src,
        const std::string& baseurl,
        const std::unordered_map<std::string, std::vector<uint8_t>>& inline_assets,
        std::unordered_map<std::string, BytesPtr>& local_data_uri_cache
    ) const {
        if (src.empty()) return nullptr;

        // 1. cid: inline attachment (normalizes <...> and case)
        if (image_detail::StartsWithCI(src, "cid:")) {
            std::string key = NormalizeCidKey(src);
            auto it = inline_assets.find(key);
            if (it != inline_assets.end() && !it->second.empty()) {
                return std::make_shared<const std::vector<uint8_t>>(it->second);
            }
            std::string key_low = image_detail::ToLowerAscii(key);
            for (const auto& kv : inline_assets) {
                if (image_detail::ToLowerAscii(NormalizeCidKey(kv.first)) == key_low && !kv.second.empty()) {
                    return std::make_shared<const std::vector<uint8_t>>(kv.second);
                }
            }
            return nullptr;
        }

        // 2. data:image/*;base64,... (PNG, JPEG, GIF, WebP, BMP, etc.)
        if (image_detail::StartsWithCI(src, "data:image/")) {
            auto it = local_data_uri_cache.find(src);
            if (it != local_data_uri_cache.end()) return it->second;
            std::vector<uint8_t> decoded;
            BytesPtr ptr;
            if (DecodeDataUriImage(src, decoded)) {
                ptr = std::make_shared<const std::vector<uint8_t>>(std::move(decoded));
            }
            local_data_uri_cache[src] = ptr;
            return ptr;
        }

        // 3. Cached remote http(s):// URL
        std::string resolved = ResolveRemoteImageUrl(src, baseurl);
        if (!resolved.empty()) {
            return Get(resolved);
        }
        return nullptr;
    }

private:
    struct Job {
        std::string url;
        bool        direct_proxy = false;
    };

    static constexpr size_t kMaxEntries = 400;
    static constexpr size_t kMaxTotalBytes = 96u * 1024u * 1024u;
    static constexpr int    kMaxWorkers = 4;

    EmailImageCache() = default;
    ~EmailImageCache() = default;

    void InsertLocked(const std::string& url, BytesPtr ptr) {
        if (auto it = cache_.find(url); it != cache_.end()) {
            total_bytes_ -= it->second->size();
            it->second = ptr;
            total_bytes_ += ptr->size();
            return;
        }
        while ((cache_.size() >= kMaxEntries || total_bytes_ + ptr->size() > kMaxTotalBytes) && !fifo_.empty()) {
            std::string old = std::move(fifo_.front());
            fifo_.pop_front();
            auto oit = cache_.find(old);
            if (oit != cache_.end()) {
                total_bytes_ -= oit->second->size();
                cache_.erase(oit);
            }
        }
        total_bytes_ += ptr->size();
        cache_[url] = std::move(ptr);
        fifo_.push_back(url);
    }

    void EnsureWorkersLocked() {
        while (worker_count_ < kMaxWorkers && worker_count_ < static_cast<int>(pending_jobs_.size())) {
            ++worker_count_;
            std::thread([this]() { WorkerLoop(); }).detach();
        }
    }

    void WorkerLoop() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait(lock, [this]() { return !pending_jobs_.empty(); });
                job = std::move(pending_jobs_.front());
                pending_jobs_.pop_front();
            }

            bm_proxy_config_t proxy{};
            proxy.mode = job.direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
            uint8_t* raw = nullptr;
            size_t   len = 0;
            bm_error_t* err = nullptr;
            bm_status_t st = bm_http_fetch_url(
                job.url.c_str(), &proxy, 10u * 1024u * 1024u, 15000, nullptr,
                &raw, &len, nullptr, &err
            );
            bm_error_free(err);

            bool ok = (st == BM_OK && raw && len > 0);
            std::vector<uint8_t> data;
            if (ok) {
                data.assign(raw, raw + len);
            }
            if (raw) bm_bytes_free(raw);

            std::vector<std::function<void()>> waiters;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (ok) {
                    InsertLocked(job.url, std::make_shared<const std::vector<uint8_t>>(std::move(data)));
                } else {
                    if (failed_.size() > 1000) failed_.clear();
                    failed_.insert(job.url);
                }
                auto it = in_flight_.find(job.url);
                if (it != in_flight_.end()) {
                    waiters = std::move(it->second);
                    in_flight_.erase(it);
                }
            }

            if (ok) {
                for (auto& cb : waiters) {
                    if (cb) cb();
                }
            }
        }
    }

    mutable std::mutex                                      mu_;
    std::condition_variable                                 cv_;
    std::unordered_map<std::string, BytesPtr>               cache_;
    std::deque<std::string>                                 fifo_;
    size_t                                                  total_bytes_ = 0;
    std::unordered_set<std::string>                         failed_;
    std::unordered_map<std::string, std::vector<std::function<void()>>> in_flight_;
    std::deque<Job>                                         pending_jobs_;
    int                                                     worker_count_ = 0;
};

// Fetches inline CID attachments (e.g. embedded screenshots/signatures in received emails)
// in a background thread. Safe to call off the UI thread while bm_client_t is open.
inline std::unordered_map<std::string, std::vector<uint8_t>> FetchInlineCidAttachments(
    bm_client_t* client,
    const std::string& account_id,
    const std::string& folder_id,
    const std::string& uid,
    const std::vector<std::pair<std::string, std::string>>& part_and_cid_list
) {
    std::unordered_map<std::string, std::vector<uint8_t>> out;
    if (!client || part_and_cid_list.empty()) return out;
    for (const auto& [part_id, raw_cid] : part_and_cid_list) {
        if (part_id.empty() || raw_cid.empty()) continue;
        uint8_t* bytes = nullptr;
        size_t len = 0;
        bm_error_t* err = nullptr;
        if (bm_fetch_attachment(client, account_id.c_str(), folder_id.c_str(), uid.c_str(),
                                part_id.c_str(), nullptr, &bytes, &len, &err) == BM_OK && bytes && len > 0) {
            std::string key = NormalizeCidKey(raw_cid);
            if (!key.empty()) {
                out[key] = std::vector<uint8_t>(bytes, bytes + len);
            }
        }
        if (bytes) bm_bytes_free(bytes);
        bm_error_free(err);
    }
    return out;
}

} // namespace BurnMail::UiCommon
