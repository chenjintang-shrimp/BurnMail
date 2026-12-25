#pragma once

#include <burnmail/burnmail.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#ifdef _MSC_VER
#pragma comment(lib, "comdlg32.lib")
#endif
#endif

namespace BurnMail::UiCommon {

struct AttachmentItem {
    std::string part_id;
    std::string filename;
    std::string mime_type;
    std::string content_id;
    uint64_t    size_bytes = 0;
    bool        is_inline  = false;
};

struct DraftAttachment {
    std::string          path;
    std::string          filename;
    std::string          mime_type;
    std::vector<uint8_t> bytes;
};

inline std::string FormatByteSize(uint64_t bytes) {
    char buf[48]{};
    if (bytes < 1024ull) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024ull) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

inline std::wstring FormatByteSizeW(uint64_t bytes) {
    std::string s = FormatByteSize(bytes);
    return std::wstring(s.begin(), s.end());
}

inline std::string SanitizeAttachmentFilename(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            out.push_back('_');
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.front() == '.' || out.front() == ' ')) out.erase(out.begin());
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    if (out.empty()) out = "attachment.bin";
    return out;
}

inline std::string GuessMimeTypeFromFilename(std::string_view filename) {
    auto dot = filename.rfind('.');
    if (dot == std::string_view::npos || dot + 1 >= filename.size()) {
        return "application/octet-stream";
    }
    std::string ext(filename.substr(dot + 1));
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (ext == "pdf")  return "application/pdf";
    if (ext == "png")  return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif")  return "image/gif";
    if (ext == "webp") return "image/webp";
    if (ext == "svg")  return "image/svg+xml";
    if (ext == "bmp")  return "image/bmp";
    if (ext == "txt" || ext == "log") return "text/plain";
    if (ext == "md" || ext == "markdown") return "text/markdown";
    if (ext == "typ")  return "text/plain";
    if (ext == "html" || ext == "htm") return "text/html";
    if (ext == "css")  return "text/css";
    if (ext == "js")   return "application/javascript";
    if (ext == "json") return "application/json";
    if (ext == "xml")  return "application/xml";
    if (ext == "csv")  return "text/csv";
    if (ext == "zip")  return "application/zip";
    if (ext == "7z")   return "application/x-7z-compressed";
    if (ext == "gz")   return "application/gzip";
    if (ext == "tar")  return "application/x-tar";
    if (ext == "doc")  return "application/msword";
    if (ext == "docx") return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    if (ext == "xls")  return "application/vnd.ms-excel";
    if (ext == "xlsx") return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    if (ext == "ppt")  return "application/vnd.ms-powerpoint";
    if (ext == "pptx") return "application/vnd.openxmlformats-officedocument.presentationml.presentation";
    if (ext == "mp3")  return "audio/mpeg";
    if (ext == "wav")  return "audio/wav";
    if (ext == "mp4")  return "video/mp4";
    return "application/octet-stream";
}

inline std::vector<AttachmentItem> ExtractVisibleAttachments(const bm_message_detail_t* detail) {
    std::vector<AttachmentItem> out;
    if (!detail || !detail->attachments || detail->attachment_count == 0) return out;
    for (size_t i = 0; i < detail->attachment_count; ++i) {
        const auto& a = detail->attachments[i];
        if (!a.part_id || !a.part_id[0]) continue;
        // Skip purely inline CID images (they are rendered directly inside HTML body)
        bool has_cid = (a.content_id && a.content_id[0] != '\0');
        if (a.is_inline && has_cid) continue;

        AttachmentItem item;
        item.part_id    = a.part_id;
        item.filename   = (a.filename && a.filename[0]) ? a.filename : ("attachment-" + item.part_id);
        item.mime_type  = (a.mime_type && a.mime_type[0]) ? a.mime_type : "application/octet-stream";
        item.content_id = has_cid ? a.content_id : "";
        item.size_bytes = a.size_bytes;
        item.is_inline  = a.is_inline;
        out.push_back(std::move(item));
    }
    return out;
}

#ifdef _WIN32
namespace att_win_detail {

inline std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

inline std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace att_win_detail

inline std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(att_win_detail::Utf8ToW(utf8));
}

inline std::string PathToUtf8(const std::filesystem::path& p) {
    return att_win_detail::WToUtf8(p.wstring());
}

inline std::vector<std::string> PickFilesToAttachWin(HWND owner) {
    std::vector<wchar_t> buf(32768, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0Documents & Images\0*.pdf;*.png;*.jpg;*.jpeg;*.gif;*.webp;*.zip;*.txt;*.md;*.docx;*.xlsx;*.pptx\0\0";
    ofn.lpstrFile   = buf.data();
    ofn.nMaxFile    = static_cast<DWORD>(buf.size());
    ofn.lpstrTitle  = L"Attach Files";
    ofn.Flags       = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;

    std::vector<std::string> paths;
    if (!GetOpenFileNameW(&ofn)) return paths;

    const wchar_t* p = buf.data();
    std::wstring first(p);
    p += first.size() + 1;
    if (*p == L'\0') {
        // Single file selected
        paths.push_back(att_win_detail::WToUtf8(first));
    } else {
        // Multi-select: first is directory, subsequent null-terminated strings are filenames
        std::filesystem::path dir(first);
        while (*p != L'\0') {
            std::wstring name(p);
            paths.push_back(att_win_detail::WToUtf8((dir / name).wstring()));
            p += name.size() + 1;
        }
    }
    return paths;
}

inline std::string PickSaveAttachmentPathWin(HWND owner, const std::string& suggested_filename) {
    std::wstring wname = att_win_detail::Utf8ToW(SanitizeAttachmentFilename(suggested_filename));
    std::vector<wchar_t> buf(MAX_PATH * 4, L'\0');
    size_t copy_n = std::min(wname.size(), buf.size() - 1);
    std::copy(wname.begin(), wname.begin() + static_cast<ptrdiff_t>(copy_n), buf.begin());

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = owner;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0\0";
    ofn.lpstrFile   = buf.data();
    ofn.nMaxFile    = static_cast<DWORD>(buf.size());
    ofn.lpstrTitle  = L"Save Attachment As";
    ofn.Flags       = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;

    if (!GetSaveFileNameW(&ofn)) return {};
    return att_win_detail::WToUtf8(std::wstring(buf.data()));
}
#else
inline std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(utf8);
}

inline std::string PathToUtf8(const std::filesystem::path& p) {
    return p.string();
}
#endif

inline bool ReadFileToDraftAttachment(
    const std::string& path_utf8,
    DraftAttachment& out,
    std::string& out_error,
    size_t max_bytes = 25u * 1024u * 1024u
) {
    std::filesystem::path p = PathFromUtf8(path_utf8);
    std::error_code ec;
    if (!std::filesystem::exists(p, ec) || !std::filesystem::is_regular_file(p, ec)) {
        out_error = "File not found.";
        return false;
    }
    uint64_t sz = std::filesystem::file_size(p, ec);
    if (ec) {
        out_error = "Unable to inspect file size.";
        return false;
    }
    if (sz > max_bytes) {
        out_error = "Attachment exceeds 25 MB limit (" + FormatByteSize(sz) + ").";
        return false;
    }
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        out_error = "Failed to open file for reading.";
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz))) {
        out_error = "Failed to read file contents.";
        return false;
    }
    out.path      = path_utf8;
    out.filename  = PathToUtf8(p.filename());
    out.mime_type = GuessMimeTypeFromFilename(out.filename);
    out.bytes     = std::move(data);
    return true;
}

inline bool WriteBytesToFile(
    const std::string& path_utf8,
    const uint8_t* data,
    size_t len,
    std::string& out_error
) {
    if (path_utf8.empty()) {
        out_error = "Empty destination path.";
        return false;
    }
    std::filesystem::path p = PathFromUtf8(path_utf8);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        out_error = "Failed to open destination file for writing.";
        return false;
    }
    if (data && len > 0) {
        ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
        if (!ofs) {
            out_error = "Failed while writing attachment bytes.";
            return false;
        }
    }
    ofs.close();
    return true;
}

} // namespace BurnMail::UiCommon
