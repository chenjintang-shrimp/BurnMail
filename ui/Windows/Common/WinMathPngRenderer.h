#pragma once

#include <burnmail/markdown.h>

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <objbase.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace BurnMail::WinCommon {

struct WinMathRenderConfig {
    bool  dark_theme   = false;
    float base_font_px = 15.0f;
};

namespace detail {

inline std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

inline std::vector<uint8_t> DecodeBase64(const std::string& b64) {
    static constexpr int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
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
        if (kDec[c] == -1) continue;
        val = (val << 6) + kDec[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

inline bool ParsePngDims(const uint8_t* bytes, size_t len, uint32_t& out_w, uint32_t& out_h) {
    if (!bytes || len < 24) return false;
    static constexpr uint8_t kSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (std::memcmp(bytes, kSig, 8) != 0) return false;
    auto be32 = [&](size_t o) -> uint32_t {
        return (static_cast<uint32_t>(bytes[o]) << 24) |
               (static_cast<uint32_t>(bytes[o + 1]) << 16) |
               (static_cast<uint32_t>(bytes[o + 2]) << 8) |
               static_cast<uint32_t>(bytes[o + 3]);
    };
    out_w = be32(16);
    out_h = be32(20);
    return out_w > 0 && out_h > 0;
}

inline ID2D1Bitmap* DecodeImageBytesToD2DBitmap(
    IWICImagingFactory* wic,
    ID2D1RenderTarget* rt,
    const uint8_t* bytes,
    size_t len
) {
    if (!wic || !rt || !bytes || len < 8) return nullptr;
    IWICStream* stream = nullptr;
    if (FAILED(wic->CreateStream(&stream)) || !stream) return nullptr;
    if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes), static_cast<DWORD>(len)))) {
        stream->Release();
        return nullptr;
    }
    IWICBitmapDecoder* decoder = nullptr;
    if (FAILED(wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
        stream->Release();
        return nullptr;
    }
    IWICBitmapFrameDecode* frame = nullptr;
    ID2D1Bitmap* bmp = nullptr;
    if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv) {
            if (SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppPBGRA,
                    WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                rt->CreateBitmapFromWicBitmap(conv, nullptr, &bmp);
            }
            conv->Release();
        }
        frame->Release();
    }
    decoder->Release();
    stream->Release();
    return bmp;
}

enum class NodeKind { Row, Text, Frac, Sqrt, Script, Delim, Accent, Space };
enum class MathStyle { Italic, Upright, Bold, Operator };

struct MathNode {
    NodeKind  kind = NodeKind::Row;
    MathStyle style = MathStyle::Italic;
    std::string text;
    std::string left_delim;
    std::string right_delim;
    float space_em = 0.0f;
    bool  is_big_op = false;
    bool  limits_above_below = false;
    bool  is_binary_op = false;
    std::vector<std::unique_ptr<MathNode>> children;
    std::unique_ptr<MathNode> num;
    std::unique_ptr<MathNode> den;
    std::unique_ptr<MathNode> base;
    std::unique_ptr<MathNode> sup;
    std::unique_ptr<MathNode> sub;
};

inline const std::unordered_map<std::string_view, std::string>& SymbolMap() {
    static const std::unordered_map<std::string_view, std::string> kSyms = {
        {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"},
        {"epsilon", "ϵ"}, {"varepsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"},
        {"theta", "θ"}, {"vartheta", "ϑ"}, {"iota", "ι"}, {"kappa", "κ"},
        {"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"},
        {"pi", "π"}, {"varpi", "ϖ"}, {"rho", "ρ"}, {"varrho", "ϱ"},
        {"sigma", "σ"}, {"varsigma", "ς"}, {"tau", "τ"}, {"upsilon", "υ"},
        {"phi", "ϕ"}, {"varphi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
        {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
        {"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"},
        {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
        {"pm", "±"}, {"mp", "∓"}, {"times", "×"}, {"div", "÷"}, {"cdot", "·"},
        {"ast", "∗"}, {"star", "⋆"}, {"circ", "∘"}, {"bullet", "•"},
        {"oplus", "⊕"}, {"otimes", "⊗"}, {"odot", "⊙"},
        {"le", "≤"}, {"leq", "≤"}, {"ge", "≥"}, {"geq", "≥"},
        {"neq", "≠"}, {"ne", "≠"}, {"approx", "≈"}, {"equiv", "≡"},
        {"sim", "∼"}, {"simeq", "≃"}, {"cong", "≅"}, {"propto", "∝"},
        {"ll", "≪"}, {"gg", "≫"}, {"perp", "⊥"}, {"parallel", "∥"},
        {"in", "∈"}, {"notin", "∉"}, {"ni", "∋"},
        {"subset", "⊂"}, {"supset", "⊃"}, {"subseteq", "⊆"}, {"supseteq", "⊇"},
        {"cup", "∪"}, {"cap", "∩"}, {"setminus", "∖"}, {"emptyset", "∅"}, {"varnothing", "∅"},
        {"forall", "∀"}, {"exists", "∃"}, {"nexists", "∄"}, {"neg", "¬"}, {"lnot", "¬"},
        {"land", "∧"}, {"wedge", "∧"}, {"lor", "∨"}, {"vee", "∨"},
        {"to", "→"}, {"rightarrow", "→"}, {"leftarrow", "←"}, {"leftrightarrow", "↔"},
        {"Rightarrow", "⇒"}, {"Leftarrow", "⇐"}, {"Leftrightarrow", "⇔"},
        {"iff", "⟺"}, {"implies", "⟹"}, {"mapsto", "↦"}, {"uparrow", "↑"}, {"downarrow", "↓"},
        {"infty", "∞"}, {"partial", "∂"}, {"nabla", "∇"}, {"therefore", "∴"}, {"because", "∵"},
        {"cdots", "⋯"}, {"ldots", "…"}, {"dots", "…"}, {"vdots", "⋮"}, {"ddots", "⋱"},
        {"prime", "′"}, {"angle", "∠"}, {"degree", "°"}, {"ell", "ℓ"}, {"hbar", "ℏ"},
        {"Re", "ℜ"}, {"Im", "ℑ"}, {"aleph", "ℵ"}, {"wp", "℘"},
        {"langle", "⟨"}, {"rangle", "⟩"}, {"lfloor", "⌊"}, {"rfloor", "⌋"},
        {"lceil", "⌈"}, {"rceil", "⌉"}, {"vert", "|"}, {"Vert", "‖"}, {"mid", "|"},
    };
    return kSyms;
}

inline bool IsUprightSym(std::string_view cmd) {
    static const std::unordered_set<std::string_view> kUp = {
        "Gamma", "Delta", "Theta", "Lambda", "Xi", "Pi", "Sigma", "Upsilon", "Phi", "Psi", "Omega",
        "pm", "mp", "times", "div", "cdot", "ast", "star", "circ", "bullet",
        "oplus", "otimes", "odot", "le", "leq", "ge", "geq", "neq", "ne",
        "approx", "equiv", "sim", "simeq", "cong", "propto", "ll", "gg", "perp", "parallel",
        "in", "notin", "ni", "subset", "supset", "subseteq", "supseteq",
        "cup", "cap", "setminus", "emptyset", "varnothing", "forall", "exists", "nexists",
        "neg", "lnot", "land", "wedge", "lor", "vee",
        "to", "rightarrow", "leftarrow", "leftrightarrow", "Rightarrow", "Leftarrow", "Leftrightarrow",
        "iff", "implies", "mapsto", "uparrow", "downarrow",
        "infty", "partial", "nabla", "therefore", "because",
        "cdots", "ldots", "dots", "vdots", "ddots", "prime", "angle", "degree",
        "Re", "Im", "aleph", "wp", "langle", "rangle", "lfloor", "rfloor", "lceil", "rceil", "vert", "Vert", "mid"
    };
    return kUp.count(cmd) != 0;
}

inline bool IsBinCmd(std::string_view cmd) {
    static const std::unordered_set<std::string_view> kBin = {
        "pm", "mp", "times", "div", "cdot", "oplus", "otimes",
        "le", "leq", "ge", "geq", "neq", "ne", "approx", "equiv", "sim", "simeq", "cong", "propto",
        "ll", "gg", "in", "notin", "ni", "subset", "supset", "subseteq", "supseteq",
        "cup", "cap", "setminus", "land", "wedge", "lor", "vee",
        "to", "rightarrow", "leftarrow", "leftrightarrow", "Rightarrow", "Leftarrow", "Leftrightarrow",
        "iff", "implies", "mapsto", "mid"
    };
    return kBin.count(cmd) != 0;
}

class LatexParser {
public:
    explicit LatexParser(std::string_view src) : src_(src) {}
    std::unique_ptr<MathNode> Parse() { return ParseRow('\0', false); }

private:
    void SkipSpaces() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_;
    }
    std::string ReadCmd() {
        if (pos_ >= src_.size()) return "";
        if (!std::isalpha(static_cast<unsigned char>(src_[pos_]))) return std::string(1, src_[pos_++]);
        size_t s = pos_;
        while (pos_ < src_.size() && std::isalpha(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        return std::string(src_.substr(s, pos_ - s));
    }
    std::string ReadRawBrace() {
        SkipSpaces();
        if (pos_ >= src_.size()) return "";
        if (src_[pos_] != '{') return std::string(1, src_[pos_++]);
        ++pos_;
        std::string out;
        int depth = 1;
        while (pos_ < src_.size() && depth > 0) {
            char c = src_[pos_++];
            if (c == '{') ++depth;
            else if (c == '}') { if (--depth == 0) break; }
            out.push_back(c);
        }
        return out;
    }
    std::string ReadDelim() {
        SkipSpaces();
        if (pos_ >= src_.size()) return "";
        if (src_[pos_] == '\\') {
            ++pos_;
            std::string cmd = ReadCmd();
            if (cmd == "{" || cmd == "}") return cmd;
            if (cmd == "|") return "‖";
            auto it = SymbolMap().find(cmd);
            return it != SymbolMap().end() ? it->second : "";
        }
        char c = src_[pos_++];
        return c == '.' ? "" : std::string(1, c);
    }
    std::unique_ptr<MathNode> ParseGroupOrAtom() {
        SkipSpaces();
        if (pos_ >= src_.size()) return std::make_unique<MathNode>();
        if (src_[pos_] == '{') { ++pos_; return ParseRow('}', false); }
        return ParsePrimary();
    }
    std::unique_ptr<MathNode> ParsePrimary() {
        SkipSpaces();
        if (pos_ >= src_.size()) return nullptr;
        char c = src_[pos_];
        if (c == '{') { ++pos_; return ParseRow('}', false); }
        if (c == '\\') {
            ++pos_;
            std::string cmd = ReadCmd();
            if (cmd.empty()) return nullptr;
            if (cmd == "frac" || cmd == "dfrac" || cmd == "tfrac") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Frac;
                n->num = ParseGroupOrAtom();
                n->den = ParseGroupOrAtom();
                return n;
            }
            if (cmd == "sqrt") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Sqrt;
                SkipSpaces();
                if (pos_ < src_.size() && src_[pos_] == '[') { ++pos_; n->sup = ParseRow(']', false); }
                n->base = ParseGroupOrAtom();
                return n;
            }
            if (cmd == "left") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Delim;
                n->left_delim = ReadDelim();
                n->base = ParseRow('\0', true);
                n->right_delim = ReadDelim();
                return n;
            }
            if (cmd == "text" || cmd == "mathrm" || cmd == "operatorname") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = ReadRawBrace();
                return n;
            }
            if (cmd == "mathbf" || cmd == "boldsymbol" || cmd == "bm") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Bold; n->text = ReadRawBrace();
                return n;
            }
            if (cmd == "mathbb") {
                std::string arg = ReadRawBrace();
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Upright;
                if (arg == "R") n->text = "ℝ"; else if (arg == "N") n->text = "ℕ";
                else if (arg == "Z") n->text = "ℤ"; else if (arg == "Q") n->text = "ℚ";
                else if (arg == "C") n->text = "ℂ"; else if (arg == "E") n->text = "𝔼";
                else if (arg == "P") n->text = "ℙ"; else { n->style = MathStyle::Bold; n->text = arg; }
                return n;
            }
            if (cmd == "hat" || cmd == "bar" || cmd == "overline" || cmd == "vec" || cmd == "tilde") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Accent; n->text = cmd; n->base = ParseGroupOrAtom();
                return n;
            }
            if (cmd == "sum" || cmd == "prod" || cmd == "coprod" || cmd == "bigcup" || cmd == "bigcap" ||
                cmd == "int" || cmd == "iint" || cmd == "iiint" || cmd == "oint") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Operator; n->is_big_op = true;
                if (cmd == "sum")         { n->text = "∑"; n->limits_above_below = true; }
                else if (cmd == "prod")   { n->text = "∏"; n->limits_above_below = true; }
                else if (cmd == "coprod") { n->text = "∐"; n->limits_above_below = true; }
                else if (cmd == "bigcup") { n->text = "⋃"; n->limits_above_below = true; }
                else if (cmd == "bigcap") { n->text = "⋂"; n->limits_above_below = true; }
                else if (cmd == "int")    { n->text = "∫"; }
                else if (cmd == "iint")   { n->text = "∬"; }
                else if (cmd == "iiint")  { n->text = "∭"; }
                else                      { n->text = "∮"; }
                return n;
            }
            if (cmd == "lim" || cmd == "limsup" || cmd == "liminf" || cmd == "sup" || cmd == "inf" ||
                cmd == "max" || cmd == "min") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = cmd; n->limits_above_below = true;
                return n;
            }
            if (cmd == "," || cmd == ":" || cmd == ";" || cmd == " " || cmd == "quad" || cmd == "qquad" || cmd == "!") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Space;
                if (cmd == ",") n->space_em = 0.17f;
                else if (cmd == ":") n->space_em = 0.22f;
                else if (cmd == ";" || cmd == " ") n->space_em = 0.28f;
                else if (cmd == "quad") n->space_em = 0.9f;
                else if (cmd == "qquad") n->space_em = 1.6f;
                else n->space_em = -0.10f;
                return n;
            }
            if (cmd == "displaystyle" || cmd == "textstyle" || cmd == "big" || cmd == "Big" ||
                cmd == "bigg" || cmd == "Bigg" || cmd == "limits" || cmd == "nolimits") {
                return std::make_unique<MathNode>();
            }
            if (cmd == "{" || cmd == "}" || cmd == "%" || cmd == "_" || cmd == "&" || cmd == "#") {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = cmd;
                return n;
            }
            auto it = SymbolMap().find(cmd);
            if (it != SymbolMap().end()) {
                auto n = std::make_unique<MathNode>();
                n->kind = NodeKind::Text; n->text = it->second;
                n->style = IsUprightSym(cmd) ? MathStyle::Upright : MathStyle::Italic;
                n->is_binary_op = IsBinCmd(cmd);
                return n;
            }
            auto n = std::make_unique<MathNode>();
            n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = cmd;
            return n;
        }
        ++pos_;
        auto n = std::make_unique<MathNode>();
        n->kind = NodeKind::Text;
        if (c == '-') { n->text = "−"; n->style = MathStyle::Upright; n->is_binary_op = true; }
        else if (c == '+' || c == '=' || c == '<' || c == '>') { n->text = std::string(1, c); n->style = MathStyle::Upright; n->is_binary_op = true; }
        else if (std::isalpha(static_cast<unsigned char>(c))) { n->text = std::string(1, c); n->style = MathStyle::Italic; }
        else if (static_cast<unsigned char>(c) >= 0x80) {
            std::string u(1, c);
            while (pos_ < src_.size() && (static_cast<unsigned char>(src_[pos_]) & 0xC0) == 0x80) u.push_back(src_[pos_++]);
            n->text = std::move(u); n->style = MathStyle::Upright;
        } else { n->text = std::string(1, c); n->style = MathStyle::Upright; }
        return n;
    }
    std::unique_ptr<MathNode> ParseAtomWithScripts() {
        auto atom = ParsePrimary();
        if (!atom) return nullptr;
        std::unique_ptr<MathNode> sup, sub;
        while (true) {
            SkipSpaces();
            if (pos_ < src_.size() && src_[pos_] == '^') { ++pos_; sup = ParseGroupOrAtom(); }
            else if (pos_ < src_.size() && src_[pos_] == '_') { ++pos_; sub = ParseGroupOrAtom(); }
            else break;
        }
        if (sup || sub) {
            auto sc = std::make_unique<MathNode>();
            sc->kind = NodeKind::Script; sc->base = std::move(atom); sc->sup = std::move(sup); sc->sub = std::move(sub);
            return sc;
        }
        return atom;
    }
    std::unique_ptr<MathNode> ParseRow(char stop_char, bool stop_on_right) {
        auto row = std::make_unique<MathNode>();
        row->kind = NodeKind::Row;
        while (pos_ < src_.size()) {
            SkipSpaces();
            if (pos_ >= src_.size()) break;
            if (stop_char != '\0' && src_[pos_] == stop_char) { ++pos_; break; }
            if (stop_on_right && src_.compare(pos_, 6, "\\right") == 0 &&
                (pos_ + 6 >= src_.size() || !std::isalpha(static_cast<unsigned char>(src_[pos_ + 6])))) {
                pos_ += 6; break;
            }
            auto ch = ParseAtomWithScripts();
            if (!ch) break;
            row->children.push_back(std::move(ch));
        }
        return row;
    }
    std::string_view src_;
    size_t pos_ = 0;
};

struct LayoutBox {
    double width = 0.0, ascent = 0.0, descent = 0.0;
    const MathNode* node = nullptr;
    double font_px = 16.0;
    bool display = false;
    double dw_baseline = 0.0;
    double rule_y = 0.0, rule_h = 0.0, rad_w = 0.0;
    struct Child { std::unique_ptr<LayoutBox> box; double x = 0.0; double by = 0.0; };
    std::vector<Child> children;
};

inline IDWriteTextFormat* MakeDWriteMathFmt(IDWriteFactory* dw, double px, MathStyle style) {
    IDWriteTextFormat* fmt = nullptr;
    DWRITE_FONT_WEIGHT w = (style == MathStyle::Bold) ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE  s = (style == MathStyle::Italic) ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    if (FAILED(dw->CreateTextFormat(L"Cambria Math", nullptr, w, s, DWRITE_FONT_STRETCH_NORMAL, static_cast<FLOAT>(px), L"en-US", &fmt)) || !fmt) {
        dw->CreateTextFormat(L"Georgia", nullptr, w, s, DWRITE_FONT_STRETCH_NORMAL, static_cast<FLOAT>(px), L"en-US", &fmt);
    }
    if (fmt) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return fmt;
}

inline std::unique_ptr<LayoutBox> LayoutNodeDW(IDWriteFactory* dw, const MathNode* node, double px, bool display) {
    auto box = std::make_unique<LayoutBox>();
    if (!node) return box;
    box->node = node; box->font_px = px; box->display = display;

    switch (node->kind) {
        case NodeKind::Space:
            box->width = std::max(0.0, static_cast<double>(node->space_em) * px);
            return box;
        case NodeKind::Text: {
            if (node->text.empty()) return box;
            double eff = node->is_big_op ? (display ? px * 1.62 : px * 1.24) : px;
            box->font_px = eff;
            std::wstring wt = Utf8ToWide(node->text);
            IDWriteTextFormat* fmt = MakeDWriteMathFmt(dw, eff, node->style);
            if (!fmt) return box;
            IDWriteTextLayout* layout = nullptr;
            if (SUCCEEDED(dw->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()), fmt, 10000.0f, 10000.0f, &layout)) && layout) {
                DWRITE_TEXT_METRICS tm{};
                layout->GetMetrics(&tm);
                DWRITE_LINE_METRICS lm{};
                UINT32 cnt = 0;
                layout->GetLineMetrics(&lm, 1, &cnt);
                box->dw_baseline = (cnt > 0 && lm.baseline > 0.0f) ? lm.baseline : eff * 0.85;
                box->width = tm.widthIncludingTrailingWhitespace + (node->style == MathStyle::Italic ? eff * 0.07 : 0.0);
                double raw_asc = std::max(eff * 0.65, box->dw_baseline * 0.82);
                double raw_dsc = std::max(eff * 0.16, (lm.height > box->dw_baseline ? (lm.height - box->dw_baseline) : eff * 0.22) * 0.78);
                if (node->is_big_op) {
                    double tot = raw_asc + raw_dsc;
                    double axis = 0.28 * px;
                    box->ascent = axis + tot * 0.5;
                    box->descent = std::max(0.0, tot * 0.5 - axis);
                } else {
                    box->ascent = raw_asc;
                    box->descent = raw_dsc;
                }
                layout->Release();
            }
            fmt->Release();
            return box;
        }
        case NodeKind::Row: {
            double cx = 0.0, masc = 0.0, mdsc = 0.0;
            for (size_t i = 0; i < node->children.size(); ++i) {
                const auto* ch = node->children[i].get();
                auto cb = LayoutNodeDW(dw, ch, px, display);
                if (cb->width <= 0.0 && cb->ascent <= 0.0 && ch->kind != NodeKind::Space) continue;
                bool prev_ok = false;
                if (i > 0) {
                    const auto* pr = node->children[i - 1].get();
                    prev_ok = !(pr->kind == NodeKind::Text && (pr->is_binary_op || pr->text == "(" || pr->text == "[" || pr->text == ","));
                }
                bool is_bin = (ch->kind == NodeKind::Text && ch->is_binary_op && prev_ok);
                bool is_com = (ch->kind == NodeKind::Text && (ch->text == "," || ch->text == ";"));
                if (is_bin) cx += px * 0.22;
                double px0 = cx;
                cx += cb->width;
                if (is_bin) cx += px * 0.22;
                else if (is_com) cx += px * 0.16;
                masc = std::max(masc, cb->ascent);
                mdsc = std::max(mdsc, cb->descent);
                box->children.push_back({ std::move(cb), px0, 0.0 });
            }
            box->width = cx; box->ascent = masc; box->descent = mdsc;
            return box;
        }
        case NodeKind::Frac: {
            double sub_px = display ? px * 0.86 : px * 0.72;
            auto nb = LayoutNodeDW(dw, node->num.get(), sub_px, false);
            auto db = LayoutNodeDW(dw, node->den.get(), sub_px, false);
            double axis = 0.28 * px;
            double rh = std::max(1.1, px * 0.062);
            double gn = display ? px * 0.16 : px * 0.12;
            double gd = display ? px * 0.18 : px * 0.13;
            double oh = px * 0.14;
            double tw = std::max(nb->width, db->width) + oh * 2.0;
            double nby = -(axis + rh * 0.5 + gn + nb->descent);
            double dby = -(axis - rh * 0.5 - gd - db->ascent);
            box->width = tw + px * 0.12;
            box->ascent = std::max(axis + rh * 0.5, -nby + nb->ascent);
            box->descent = std::max(0.0, dby + db->descent);
            box->rule_y = -axis; box->rule_h = rh;
            double pad = px * 0.06;
            box->children.push_back({ std::move(nb), pad + (tw - nb->width) * 0.5, nby });
            box->children.push_back({ std::move(db), pad + (tw - db->width) * 0.5, dby });
            return box;
        }
        case NodeKind::Sqrt: {
            auto ib = LayoutNodeDW(dw, node->base.get(), px, display);
            double rh = std::max(1.0, px * 0.058);
            double tg = px * 0.22;
            double rw = px * 0.58;
            double ie = 0.0;
            std::unique_ptr<LayoutBox> idx;
            if (node->sup) { idx = LayoutNodeDW(dw, node->sup.get(), px * 0.58, false); ie = std::max(0.0, idx->width - rw * 0.45); }
            box->rule_y = -(ib->ascent + tg); box->rule_h = rh; box->rad_w = rw;
            double ix = ie + rw + px * 0.08;
            box->width = ix + ib->width + px * 0.12;
            box->ascent = ib->ascent + tg + rh;
            box->descent = ib->descent + px * 0.06;
            if (idx) {
                double iby = -(ib->ascent * 0.48 + idx->descent);
                box->ascent = std::max(box->ascent, -iby + idx->ascent);
                box->children.push_back({ std::move(idx), ie, iby });
            }
            box->children.push_back({ std::move(ib), ix, 0.0 });
            return box;
        }
        case NodeKind::Script: {
            auto bb = LayoutNodeDW(dw, node->base.get(), px, display);
            double spx = std::max(8.5, px * 0.68);
            auto supb = node->sup ? LayoutNodeDW(dw, node->sup.get(), spx, false) : nullptr;
            auto subb = node->sub ? LayoutNodeDW(dw, node->sub.get(), spx, false) : nullptr;
            if (display && node->base && node->base->limits_above_below) {
                double tw = bb->width;
                if (supb) tw = std::max(tw, supb->width);
                if (subb) tw = std::max(tw, subb->width);
                double gap = px * 0.14;
                double masc = bb->ascent, mdsc = bb->descent;
                box->children.push_back({ std::move(bb), (tw - bb->width) * 0.5, 0.0 });
                if (supb) { double sy = -(masc + gap + supb->descent); masc = -sy + supb->ascent; box->children.push_back({ std::move(supb), (tw - supb->width) * 0.5, sy }); }
                if (subb) { double sy = mdsc + gap + subb->ascent; mdsc = sy + subb->descent; box->children.push_back({ std::move(subb), (tw - subb->width) * 0.5, sy }); }
                box->width = tw + px * 0.14; box->ascent = masc; box->descent = mdsc;
                return box;
            }
            double sx = bb->width + px * 0.04, sw = 0.0, masc = bb->ascent, mdsc = bb->descent;
            box->children.push_back({ std::move(bb), 0.0, 0.0 });
            if (supb) { double sy = -(std::max(masc - 0.28 * px, 0.40 * px) + supb->descent * 0.5); masc = std::max(masc, -sy + supb->ascent); sw = std::max(sw, supb->width); box->children.push_back({ std::move(supb), sx, sy }); }
            if (subb) { double sy = std::max(mdsc + 0.12 * px, 0.24 * px) + subb->ascent * 0.35; mdsc = std::max(mdsc, sy + subb->descent); sw = std::max(sw, subb->width); box->children.push_back({ std::move(subb), sx, sy }); }
            box->width = sx + sw + px * 0.04; box->ascent = masc; box->descent = mdsc;
            return box;
        }
        case NodeKind::Delim: {
            auto ib = LayoutNodeDW(dw, node->base.get(), px, display);
            double dpx = std::max(px, (ib->ascent + ib->descent) * 0.92);
            double lw = node->left_delim.empty() ? 0.0 : dpx * 0.36;
            double rw = node->right_delim.empty() ? 0.0 : dpx * 0.36;
            box->width = lw + ib->width + rw + px * 0.12;
            box->ascent = std::max(ib->ascent, dpx * 0.60);
            box->descent = std::max(ib->descent, dpx * 0.25);
            box->font_px = dpx;
            box->children.push_back({ std::move(ib), lw + px * 0.06, 0.0 });
            return box;
        }
        case NodeKind::Accent: {
            auto ib = LayoutNodeDW(dw, node->base.get(), px, display);
            double gap = px * 0.14;
            box->width = ib->width; box->ascent = ib->ascent + gap + px * 0.18; box->descent = ib->descent;
            box->rule_y = -(ib->ascent + gap); box->rule_h = std::max(1.0, px * 0.055);
            box->children.push_back({ std::move(ib), 0.0, 0.0 });
            return box;
        }
    }
    return box;
}

inline void DrawBoxDW(ID2D1RenderTarget* rt, IDWriteFactory* dw, ID2D1SolidColorBrush* br, const LayoutBox* box, double x, double by) {
    if (!box || !box->node) return;
    const MathNode* n = box->node;
    switch (n->kind) {
        case NodeKind::Space: break;
        case NodeKind::Text: {
            if (n->text.empty()) break;
            std::wstring wt = Utf8ToWide(n->text);
            IDWriteTextFormat* fmt = MakeDWriteMathFmt(dw, box->font_px, n->style);
            if (!fmt) break;
            IDWriteTextLayout* layout = nullptr;
            if (SUCCEEDED(dw->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()), fmt, 10000.0f, 10000.0f, &layout)) && layout) {
                double draw_y = by - box->dw_baseline;
                if (n->is_big_op) {
                    DWRITE_LINE_METRICS lm{}; UINT32 cnt = 0;
                    layout->GetLineMetrics(&lm, 1, &cnt);
                    double axis_y = by - 0.28 * (box->font_px / (box->display ? 1.62 : 1.24));
                    draw_y = axis_y - (cnt > 0 ? lm.height * 0.5 : box->font_px * 0.5);
                }
                rt->DrawTextLayout(D2D1::Point2F(static_cast<FLOAT>(x), static_cast<FLOAT>(draw_y)), layout, br);
                layout->Release();
            }
            fmt->Release();
            break;
        }
        case NodeKind::Row:
        case NodeKind::Script:
            for (const auto& c : box->children) DrawBoxDW(rt, dw, br, c.box.get(), x + c.x, by + c.by);
            break;
        case NodeKind::Frac: {
            double pad = box->font_px * 0.06;
            rt->FillRectangle(D2D1::RectF(
                static_cast<FLOAT>(x + pad),
                static_cast<FLOAT>(by + box->rule_y - box->rule_h * 0.5),
                static_cast<FLOAT>(x + box->width - pad),
                static_cast<FLOAT>(by + box->rule_y + box->rule_h * 0.5)), br);
            for (const auto& c : box->children) DrawBoxDW(rt, dw, br, c.box.get(), x + c.x, by + c.by);
            break;
        }
        case NodeKind::Sqrt: {
            const auto& inner = box->children.back();
            double rl = x + inner.x - box->rad_w - box->font_px * 0.08;
            double bar_y = by + box->rule_y;
            double bot_y = by + inner.box->descent + box->font_px * 0.04;
            double mid_y = by - inner.box->ascent * 0.30;
            FLOAT sw = static_cast<FLOAT>(box->rule_h * 1.15);
            rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(rl), static_cast<FLOAT>(mid_y + box->font_px * 0.08)),
                         D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w * 0.24), static_cast<FLOAT>(mid_y)), br, sw);
            rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w * 0.24), static_cast<FLOAT>(mid_y)),
                         D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w * 0.52), static_cast<FLOAT>(bot_y)), br, sw);
            rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w * 0.52), static_cast<FLOAT>(bot_y)),
                         D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w), static_cast<FLOAT>(bar_y)), br, sw);
            rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(rl + box->rad_w), static_cast<FLOAT>(bar_y)),
                         D2D1::Point2F(static_cast<FLOAT>(x + box->width - box->font_px * 0.08), static_cast<FLOAT>(bar_y)), br, sw);
            for (const auto& c : box->children) DrawBoxDW(rt, dw, br, c.box.get(), x + c.x, by + c.by);
            break;
        }
        case NodeKind::Delim: {
            auto draw_d = [&](const std::string& s, double dx) {
                if (s.empty()) return;
                std::wstring wt = Utf8ToWide(s);
                IDWriteTextFormat* fmt = MakeDWriteMathFmt(dw, box->font_px, MathStyle::Upright);
                if (!fmt) return;
                IDWriteTextLayout* layout = nullptr;
                if (SUCCEEDED(dw->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()), fmt, 1000.0f, 1000.0f, &layout)) && layout) {
                    DWRITE_LINE_METRICS lm{}; UINT32 cnt = 0; layout->GetLineMetrics(&lm, 1, &cnt);
                    double mid_y = by - (box->ascent - box->descent) * 0.5;
                    rt->DrawTextLayout(D2D1::Point2F(static_cast<FLOAT>(dx), static_cast<FLOAT>(mid_y - (cnt > 0 ? lm.height * 0.5 : box->font_px * 0.5))), layout, br);
                    layout->Release();
                }
                fmt->Release();
            };
            draw_d(n->left_delim, x);
            for (const auto& c : box->children) DrawBoxDW(rt, dw, br, c.box.get(), x + c.x, by + c.by);
            if (!n->right_delim.empty()) draw_d(n->right_delim, x + box->width - box->font_px * 0.36);
            break;
        }
        case NodeKind::Accent: {
            for (const auto& c : box->children) DrawBoxDW(rt, dw, br, c.box.get(), x + c.x, by + c.by);
            FLOAT ay = static_cast<FLOAT>(by + box->rule_y);
            FLOAT sw = static_cast<FLOAT>(box->rule_h);
            if (n->text == "bar" || n->text == "overline") {
                rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(x), ay), D2D1::Point2F(static_cast<FLOAT>(x + box->width), ay), br, sw);
            } else if (n->text == "hat") {
                FLOAT cx = static_cast<FLOAT>(x + box->width * 0.5);
                FLOAT hw = static_cast<FLOAT>(std::min(box->width * 0.45, box->font_px * 0.35));
                rt->DrawLine(D2D1::Point2F(cx - hw, ay + static_cast<FLOAT>(box->font_px * 0.08)), D2D1::Point2F(cx, ay - static_cast<FLOAT>(box->font_px * 0.10)), br, sw);
                rt->DrawLine(D2D1::Point2F(cx, ay - static_cast<FLOAT>(box->font_px * 0.10)), D2D1::Point2F(cx + hw, ay + static_cast<FLOAT>(box->font_px * 0.08)), br, sw);
            } else if (n->text == "vec") {
                rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(x), ay), D2D1::Point2F(static_cast<FLOAT>(x + box->width), ay), br, sw);
                rt->DrawLine(D2D1::Point2F(static_cast<FLOAT>(x + box->width), ay), D2D1::Point2F(static_cast<FLOAT>(x + box->width - box->font_px * 0.16), ay - static_cast<FLOAT>(box->font_px * 0.10)), br, sw);
            }
            break;
        }
    }
}

} // namespace detail

// Shared Windows Direct2D + DirectWrite + WIC 2x HiDPI LaTeX -> PNG renderer callback.
inline bool BURNMAIL_CALL RenderLatexToPngWin(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
) {
    if (!latex_utf8 || latex_len == 0 || !out_png) return false;
    WinMathRenderConfig cfg{};
    if (user_data) cfg = *static_cast<const WinMathRenderConfig*>(user_data);

    detail::LatexParser parser(std::string_view(latex_utf8, latex_len));
    auto ast = parser.Parse();
    if (!ast) return false;

    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool com_init = SUCCEEDED(com_hr);

    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICImagingFactory* wic = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d)) || !d2d) {
        if (com_init) CoUninitialize();
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dw))) || !dw) {
        d2d->Release();
        if (com_init) CoUninitialize();
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) || !wic) {
        dw->Release(); d2d->Release();
        if (com_init) CoUninitialize();
        return false;
    }

    double base_px = is_display ? (cfg.base_font_px * 1.18) : cfg.base_font_px;
    auto box = detail::LayoutNodeDW(dw, ast.get(), base_px, is_display);
    bool ok = false;

    if (box && box->width > 0.5) {
        constexpr double kScale = 2.0;
        double pad_x = is_display ? 8.0 : 3.0;
        double pad_y = is_display ? 5.0 : 2.0;
        double log_w = std::ceil(box->width + pad_x * 2.0);
        double log_h = std::ceil(box->ascent + box->descent + pad_y * 2.0);
        UINT pix_w = std::max<UINT>(2u, static_cast<UINT>(std::ceil(log_w * kScale)));
        UINT pix_h = std::max<UINT>(2u, static_cast<UINT>(std::ceil(log_h * kScale)));

        IWICBitmap* bmp = nullptr;
        if (SUCCEEDED(wic->CreateBitmap(pix_w, pix_h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp)) && bmp) {
            D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<FLOAT>(96.0 * kScale), static_cast<FLOAT>(96.0 * kScale));
            ID2D1RenderTarget* rt = nullptr;
            if (SUCCEEDED(d2d->CreateWicBitmapRenderTarget(bmp, props, &rt)) && rt) {
                rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                ID2D1SolidColorBrush* br = nullptr;
                D2D1_COLOR_F ink = cfg.dark_theme
                    ? D2D1::ColorF(0.945f, 0.945f, 0.945f, 1.0f)
                    : D2D1::ColorF(0.118f, 0.118f, 0.118f, 1.0f);
                rt->CreateSolidColorBrush(ink, &br);
                if (br) {
                    rt->BeginDraw();
                    rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
                    detail::DrawBoxDW(rt, dw, br, box.get(), pad_x, pad_y + box->ascent);
                    rt->EndDraw();
                    br->Release();
                }
                rt->Release();

                // Encode WIC bitmap to PNG in memory
                IStream* mem = nullptr;
                if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &mem)) && mem) {
                    IWICBitmapEncoder* enc = nullptr;
                    if (SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && enc) {
                        if (SUCCEEDED(enc->Initialize(mem, WICBitmapEncoderNoCache))) {
                            IWICBitmapFrameEncode* frame = nullptr;
                            if (SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && frame) {
                                if (SUCCEEDED(frame->Initialize(nullptr)) &&
                                    SUCCEEDED(frame->SetSize(pix_w, pix_h))) {
                                    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                                    frame->SetPixelFormat(&fmt);
                                    if (SUCCEEDED(frame->WriteSource(bmp, nullptr)) &&
                                        SUCCEEDED(frame->Commit()) &&
                                        SUCCEEDED(enc->Commit())) {
                                        STATSTG st{};
                                        if (SUCCEEDED(mem->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > 0) {
                                            size_t sz = static_cast<size_t>(st.cbSize.QuadPart);
                                            LARGE_INTEGER zero{};
                                            mem->Seek(zero, STREAM_SEEK_SET, nullptr);
                                            auto* buf = static_cast<uint8_t*>(std::malloc(sz));
                                            ULONG got = 0;
                                            if (buf && SUCCEEDED(mem->Read(buf, static_cast<ULONG>(sz), &got)) && got > 0) {
                                                out_png->png_bytes      = buf;
                                                out_png->png_len        = got;
                                                out_png->display_width  = static_cast<float>(log_w);
                                                out_png->display_height = static_cast<float>(log_h);
                                                out_png->baseline_px    = is_display ? 0.0f : static_cast<float>(-(box->descent + pad_y));
                                                ok = true;
                                            } else {
                                                std::free(buf);
                                            }
                                        }
                                    }
                                }
                                frame->Release();
                            }
                        }
                        enc->Release();
                    }
                    mem->Release();
                }
            }
            bmp->Release();
        }
    }

    wic->Release();
    dw->Release();
    d2d->Release();
    if (com_init) CoUninitialize();
    return ok;
}

} // namespace BurnMail::WinCommon
