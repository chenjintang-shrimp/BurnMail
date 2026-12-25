#include "MathPngRenderer.h"

#include <cairo/cairo.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace BurnMail::Gnome {
namespace {

enum class NodeKind {
    Row,
    Text,
    Frac,
    Sqrt,
    Script,
    Delim,
    Accent,
    Space
};

enum class MathStyle {
    Italic,
    Upright,
    Bold,
    Operator
};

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

const std::unordered_map<std::string_view, std::string>& SymbolMap() {
    static const std::unordered_map<std::string_view, std::string> kSyms = {
        // Lowercase Greek
        {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"},
        {"epsilon", "ϵ"}, {"varepsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"},
        {"theta", "θ"}, {"vartheta", "ϑ"}, {"iota", "ι"}, {"kappa", "κ"},
        {"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"},
        {"pi", "π"}, {"varpi", "ϖ"}, {"rho", "ρ"}, {"varrho", "ϱ"},
        {"sigma", "σ"}, {"varsigma", "ς"}, {"tau", "τ"}, {"upsilon", "υ"},
        {"phi", "ϕ"}, {"varphi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
        // Uppercase Greek
        {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
        {"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"},
        {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
        // Operators & relations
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

bool IsUprightSymbol(std::string_view cmd) {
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

bool IsBinaryOrRelCmd(std::string_view cmd) {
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

bool IsNamedFunction(std::string_view cmd) {
    static const std::unordered_set<std::string_view> kFn = {
        "sin", "cos", "tan", "cot", "sec", "csc", "arcsin", "arccos", "arctan",
        "sinh", "cosh", "tanh", "log", "ln", "lg", "exp", "det", "dim", "ker",
        "deg", "gcd", "hom", "arg", "max", "min", "sup", "inf", "lim", "limsup", "liminf", "Pr", "mod"
    };
    return kFn.count(cmd) != 0;
}

class LatexParser {
public:
    explicit LatexParser(std::string_view src) : src_(src) {}

    std::unique_ptr<MathNode> Parse() {
        return ParseRow('\0', false);
    }

private:
    void SkipSpaces() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    std::string ReadCommandName() {
        if (pos_ >= src_.size()) return "";
        if (!std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
            return std::string(1, src_[pos_++]);
        }
        size_t start = pos_;
        while (pos_ < src_.size() && std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        return std::string(src_.substr(start, pos_ - start));
    }

    std::string ReadRawBraceText() {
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

    std::string ReadDelimToken() {
        SkipSpaces();
        if (pos_ >= src_.size()) return "";
        if (src_[pos_] == '\\') {
            ++pos_;
            std::string cmd = ReadCommandName();
            if (cmd == "{" || cmd == "}") return cmd;
            if (cmd == "|") return "‖";
            auto it = SymbolMap().find(cmd);
            if (it != SymbolMap().end()) return it->second;
            return "";
        }
        char c = src_[pos_++];
        if (c == '.') return "";
        return std::string(1, c);
    }

    std::unique_ptr<MathNode> ParseGroupOrAtom() {
        SkipSpaces();
        if (pos_ >= src_.size()) return std::make_unique<MathNode>();
        if (src_[pos_] == '{') {
            ++pos_;
            return ParseRow('}', false);
        }
        return ParsePrimary();
    }

    std::unique_ptr<MathNode> ParsePrimary() {
        SkipSpaces();
        if (pos_ >= src_.size()) return nullptr;
        char c = src_[pos_];

        if (c == '{') {
            ++pos_;
            return ParseRow('}', false);
        }

        if (c == '\\') {
            ++pos_;
            std::string cmd = ReadCommandName();
            if (cmd.empty()) return nullptr;

            if (cmd == "frac" || cmd == "dfrac" || cmd == "tfrac") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Frac;
                node->num = ParseGroupOrAtom();
                node->den = ParseGroupOrAtom();
                return node;
            }
            if (cmd == "sqrt") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Sqrt;
                SkipSpaces();
                if (pos_ < src_.size() && src_[pos_] == '[') {
                    ++pos_;
                    node->sup = ParseRow(']', false);
                }
                node->base = ParseGroupOrAtom();
                return node;
            }
            if (cmd == "left") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Delim;
                node->left_delim = ReadDelimToken();
                node->base = ParseRow('\0', true);
                node->right_delim = ReadDelimToken();
                return node;
            }
            if (cmd == "text" || cmd == "mathrm" || cmd == "operatorname") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Upright;
                node->text = ReadRawBraceText();
                return node;
            }
            if (cmd == "mathbf" || cmd == "boldsymbol" || cmd == "bm") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Bold;
                node->text = ReadRawBraceText();
                return node;
            }
            if (cmd == "mathbb") {
                std::string arg = ReadRawBraceText();
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Upright;
                if (arg == "R") node->text = "ℝ";
                else if (arg == "N") node->text = "ℕ";
                else if (arg == "Z") node->text = "ℤ";
                else if (arg == "Q") node->text = "ℚ";
                else if (arg == "C") node->text = "ℂ";
                else if (arg == "E") node->text = "𝔼";
                else if (arg == "P") node->text = "ℙ";
                else { node->style = MathStyle::Bold; node->text = arg; }
                return node;
            }
            if (cmd == "hat" || cmd == "bar" || cmd == "overline" || cmd == "vec" || cmd == "tilde") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Accent;
                node->text = cmd;
                node->base = ParseGroupOrAtom();
                return node;
            }
            if (cmd == "sum" || cmd == "prod" || cmd == "coprod" || cmd == "bigcup" || cmd == "bigcap" ||
                cmd == "int" || cmd == "iint" || cmd == "iiint" || cmd == "oint") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Operator;
                node->is_big_op = true;
                if (cmd == "sum")        { node->text = "∑"; node->limits_above_below = true; }
                else if (cmd == "prod")  { node->text = "∏"; node->limits_above_below = true; }
                else if (cmd == "coprod"){ node->text = "∐"; node->limits_above_below = true; }
                else if (cmd == "bigcup"){ node->text = "⋃"; node->limits_above_below = true; }
                else if (cmd == "bigcap"){ node->text = "⋂"; node->limits_above_below = true; }
                else if (cmd == "int")   { node->text = "∫"; node->limits_above_below = false; }
                else if (cmd == "iint")  { node->text = "∬"; node->limits_above_below = false; }
                else if (cmd == "iiint") { node->text = "∭"; node->limits_above_below = false; }
                else if (cmd == "oint")  { node->text = "∮"; node->limits_above_below = false; }
                return node;
            }
            if (cmd == "lim" || cmd == "limsup" || cmd == "liminf" || cmd == "sup" || cmd == "inf" ||
                cmd == "max" || cmd == "min") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Upright;
                node->text = cmd;
                node->limits_above_below = true;
                return node;
            }
            if (cmd == "," || cmd == ":" || cmd == ";" || cmd == " " || cmd == "quad" || cmd == "qquad" || cmd == "!") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Space;
                if (cmd == ",") node->space_em = 0.17f;
                else if (cmd == ":") node->space_em = 0.22f;
                else if (cmd == ";" || cmd == " ") node->space_em = 0.28f;
                else if (cmd == "quad") node->space_em = 0.9f;
                else if (cmd == "qquad") node->space_em = 1.6f;
                else node->space_em = -0.10f;
                return node;
            }
            if (cmd == "displaystyle" || cmd == "textstyle" || cmd == "big" || cmd == "Big" || cmd == "bigg" || cmd == "Bigg" || cmd == "limits" || cmd == "nolimits") {
                return std::make_unique<MathNode>(); // Empty skip
            }
            if (cmd == "{" || cmd == "}" || cmd == "%" || cmd == "_" || cmd == "&" || cmd == "#") {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->style = MathStyle::Upright;
                node->text = cmd;
                return node;
            }

            auto it = SymbolMap().find(cmd);
            if (it != SymbolMap().end()) {
                auto node = std::make_unique<MathNode>();
                node->kind = NodeKind::Text;
                node->text = it->second;
                node->style = IsUprightSymbol(cmd) ? MathStyle::Upright : MathStyle::Italic;
                node->is_binary_op = IsBinaryOrRelCmd(cmd);
                return node;
            }

            auto node = std::make_unique<MathNode>();
            node->kind = NodeKind::Text;
            node->style = IsNamedFunction(cmd) ? MathStyle::Upright : MathStyle::Upright;
            node->text = cmd;
            return node;
        }

        // Single ASCII character or UTF-8 glyph
        ++pos_;
        auto node = std::make_unique<MathNode>();
        node->kind = NodeKind::Text;
        if (c == '-') {
            node->text = "−"; // True mathematical minus sign!
            node->style = MathStyle::Upright;
            node->is_binary_op = true;
        } else if (c == '+' || c == '=' || c == '<' || c == '>') {
            node->text = std::string(1, c);
            node->style = MathStyle::Upright;
            node->is_binary_op = true;
        } else if (std::isalpha(static_cast<unsigned char>(c))) {
            node->text = std::string(1, c);
            node->style = MathStyle::Italic;
        } else if (static_cast<unsigned char>(c) >= 0x80) {
            std::string utf8(1, c);
            while (pos_ < src_.size() && (static_cast<unsigned char>(src_[pos_]) & 0xC0) == 0x80) {
                utf8.push_back(src_[pos_++]);
            }
            node->text = std::move(utf8);
            node->style = MathStyle::Upright;
        } else {
            node->text = std::string(1, c);
            node->style = MathStyle::Upright;
        }
        return node;
    }

    std::unique_ptr<MathNode> ParseAtomWithScripts() {
        auto atom = ParsePrimary();
        if (!atom) return nullptr;

        std::unique_ptr<MathNode> sup, sub;
        while (true) {
            SkipSpaces();
            if (pos_ < src_.size() && src_[pos_] == '^') {
                ++pos_;
                sup = ParseGroupOrAtom();
            } else if (pos_ < src_.size() && src_[pos_] == '_') {
                ++pos_;
                sub = ParseGroupOrAtom();
            } else {
                break;
            }
        }
        if (sup || sub) {
            auto sc = std::make_unique<MathNode>();
            sc->kind = NodeKind::Script;
            sc->base = std::move(atom);
            sc->sup  = std::move(sup);
            sc->sub  = std::move(sub);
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
            if (stop_char != '\0' && src_[pos_] == stop_char) {
                ++pos_;
                break;
            }
            if (stop_on_right && src_.compare(pos_, 6, "\\right") == 0 &&
                (pos_ + 6 >= src_.size() || !std::isalpha(static_cast<unsigned char>(src_[pos_ + 6])))) {
                pos_ += 6;
                break;
            }
            auto child = ParseAtomWithScripts();
            if (!child) break;
            row->children.push_back(std::move(child));
        }
        return row;
    }

    std::string_view src_;
    size_t pos_ = 0;
};

struct LayoutBox {
    double width   = 0.0;
    double ascent  = 0.0; // Distance above math baseline
    double descent = 0.0; // Distance below math baseline

    // Internal positioned draw state
    const MathNode* node = nullptr;
    double font_px = 16.0;
    bool   display = false;
    double pango_baseline = 0.0;
    double ink_offset_x   = 0.0;

    struct PlacedChild {
        std::unique_ptr<LayoutBox> box;
        double x = 0.0;
        double baseline_y = 0.0; // Offset relative to parent baseline (+down, -up)
    };
    std::vector<PlacedChild> children;

    // Extra geometry for frac/sqrt/accent/delim
    double rule_y = 0.0;
    double rule_h = 0.0;
    double rad_w  = 0.0;
};

PangoFontDescription* MakeMathFont(double px, MathStyle style) {
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, "Noto Serif, DejaVu Serif, Serif");
    pango_font_description_set_absolute_size(desc, static_cast<int>(std::round(px * PANGO_SCALE)));
    pango_font_description_set_style(desc, style == MathStyle::Italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
    pango_font_description_set_weight(desc, style == MathStyle::Bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
    return desc;
}

std::unique_ptr<LayoutBox> LayoutNode(cairo_t* cr, const MathNode* node, double px, bool display) {
    auto box = std::make_unique<LayoutBox>();
    if (!node) return box;
    box->node = node;
    box->font_px = px;
    box->display = display;

    switch (node->kind) {
        case NodeKind::Space:
            box->width = std::max(0.0, static_cast<double>(node->space_em) * px);
            return box;

        case NodeKind::Text: {
            if (node->text.empty()) return box;
            double eff_px = node->is_big_op ? (display ? px * 1.62 : px * 1.24) : px;
            box->font_px = eff_px;

            PangoLayout* layout = pango_cairo_create_layout(cr);
            PangoFontDescription* desc = MakeMathFont(eff_px, node->style);
            pango_layout_set_font_description(layout, desc);
            pango_layout_set_text(layout, node->text.c_str(), -1);

            PangoRectangle ink{}, logical{};
            pango_layout_get_extents(layout, &ink, &logical);
            double bl = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
            double log_w = static_cast<double>(logical.width) / PANGO_SCALE;
            double ink_right = static_cast<double>(ink.x + ink.width) / PANGO_SCALE;
            double ink_left = static_cast<double>(ink.x) / PANGO_SCALE;
            double ink_top = static_cast<double>(ink.y) / PANGO_SCALE;
            double ink_bot = static_cast<double>(ink.y + ink.height) / PANGO_SCALE;

            box->ink_offset_x = ink_left < 0.0 ? -ink_left : 0.0;
            box->width = std::max(log_w, ink_right) + box->ink_offset_x + (node->style == MathStyle::Italic ? eff_px * 0.05 : 0.0);
            box->pango_baseline = bl;

            double raw_ascent  = std::max(bl - ink_top, eff_px * 0.55);
            double raw_descent = std::max(ink_bot - bl, eff_px * 0.14);

            if (node->is_big_op) {
                // Center big operator vertically around math axis (0.28 * px)
                double total_h = raw_ascent + raw_descent;
                double axis = 0.28 * px;
                box->ascent  = axis + total_h * 0.5;
                box->descent = std::max(0.0, total_h * 0.5 - axis);
            } else {
                box->ascent  = raw_ascent;
                box->descent = raw_descent;
            }

            pango_font_description_free(desc);
            g_object_unref(layout);
            return box;
        }

        case NodeKind::Row: {
            double cursor_x = 0.0;
            double max_asc = 0.0, max_dsc = 0.0;

            for (size_t i = 0; i < node->children.size(); ++i) {
                const auto* ch = node->children[i].get();
                auto cbox = LayoutNode(cr, ch, px, display);
                if (cbox->width <= 0.0 && cbox->ascent <= 0.0 && cbox->descent <= 0.0 && ch->kind != NodeKind::Space) {
                    continue;
                }

                // TeX binary/relation spacing: unary leading '-' or after '(' / binary op gets no extra gap
                bool prev_allows_binary = false;
                if (i > 0) {
                    const auto* prev = node->children[i - 1].get();
                    prev_allows_binary = !(prev->kind == NodeKind::Text &&
                        (prev->is_binary_op || prev->text == "(" || prev->text == "[" || prev->text == ","));
                }
                bool is_bin = (ch->kind == NodeKind::Text && ch->is_binary_op && prev_allows_binary);
                bool is_comma = (ch->kind == NodeKind::Text && (ch->text == "," || ch->text == ";"));

                if (is_bin) cursor_x += px * 0.22;

                double placed_x = cursor_x;
                cursor_x += cbox->width;

                if (is_bin) cursor_x += px * 0.22;
                else if (is_comma) cursor_x += px * 0.16;

                max_asc = std::max(max_asc, cbox->ascent);
                max_dsc = std::max(max_dsc, cbox->descent);
                box->children.push_back({ std::move(cbox), placed_x, 0.0 });
            }
            box->width   = cursor_x;
            box->ascent  = max_asc;
            box->descent = max_dsc;
            return box;
        }

        case NodeKind::Frac: {
            double sub_px = display ? px * 0.86 : px * 0.72;
            auto nbox = LayoutNode(cr, node->num.get(), sub_px, false);
            auto dbox = LayoutNode(cr, node->den.get(), sub_px, false);

            double axis = 0.28 * px;
            double rule_h = std::max(1.1, px * 0.062);
            double gap_num = display ? px * 0.16 : px * 0.12;
            double gap_den = display ? px * 0.18 : px * 0.13;
            double overhang = px * 0.14;
            double inner_w = std::max(nbox->width, dbox->width);
            double total_w = inner_w + overhang * 2.0;

            double num_base_y = -(axis + rule_h * 0.5 + gap_num + nbox->descent);
            double den_base_y = -(axis - rule_h * 0.5 - gap_den - dbox->ascent);

            box->width   = total_w + px * 0.12; // Small side breathing room
            box->ascent  = std::max(axis + rule_h * 0.5, -num_base_y + nbox->ascent);
            box->descent = std::max(0.0, den_base_y + dbox->descent);
            box->rule_y  = -axis;
            box->rule_h  = rule_h;

            double side_pad = px * 0.06;
            double num_x = side_pad + (total_w - nbox->width) * 0.5;
            double den_x = side_pad + (total_w - dbox->width) * 0.5;
            box->children.push_back({ std::move(nbox), num_x, num_base_y });
            box->children.push_back({ std::move(dbox), den_x, den_base_y });
            return box;
        }

        case NodeKind::Sqrt: {
            auto ibox = LayoutNode(cr, node->base.get(), px, display);
            double rule_h = std::max(1.0, px * 0.058);
            double top_gap = px * 0.22;
            double rad_w = px * 0.58;
            double idx_extra_x = 0.0;

            std::unique_ptr<LayoutBox> idx_box;
            if (node->sup) {
                idx_box = LayoutNode(cr, node->sup.get(), px * 0.58, false);
                idx_extra_x = std::max(0.0, idx_box->width - rad_w * 0.45);
            }

            double bar_y = -(ibox->ascent + top_gap);
            box->rule_y = bar_y;
            box->rule_h = rule_h;
            box->rad_w  = rad_w;

            double inner_x = idx_extra_x + rad_w + px * 0.08;
            box->width   = inner_x + ibox->width + px * 0.12;
            box->ascent  = ibox->ascent + top_gap + rule_h;
            box->descent = ibox->descent + px * 0.06;

            if (idx_box) {
                double idx_base_y = -(ibox->ascent * 0.48 + idx_box->descent);
                box->ascent = std::max(box->ascent, -idx_base_y + idx_box->ascent);
                box->children.push_back({ std::move(idx_box), idx_extra_x, idx_base_y });
            }
            box->children.push_back({ std::move(ibox), inner_x, 0.0 });
            return box;
        }

        case NodeKind::Script: {
            auto bbox = LayoutNode(cr, node->base.get(), px, display);
            double scr_px = std::max(8.5, px * 0.68);
            std::unique_ptr<LayoutBox> sup_box = node->sup ? LayoutNode(cr, node->sup.get(), scr_px, false) : nullptr;
            std::unique_ptr<LayoutBox> sub_box = node->sub ? LayoutNode(cr, node->sub.get(), scr_px, false) : nullptr;

            bool stack_limits = display && node->base && node->base->limits_above_below;
            if (stack_limits) {
                double total_w = bbox->width;
                if (sup_box) total_w = std::max(total_w, sup_box->width);
                if (sub_box) total_w = std::max(total_w, sub_box->width);

                double gap = px * 0.14;
                double base_x = (total_w - bbox->width) * 0.5;
                double max_asc = bbox->ascent;
                double max_dsc = bbox->descent;

                box->children.push_back({ std::move(bbox), base_x, 0.0 });
                if (sup_box) {
                    double sy = -(max_asc + gap + sup_box->descent);
                    max_asc = -sy + sup_box->ascent;
                    double sx = (total_w - sup_box->width) * 0.5;
                    box->children.push_back({ std::move(sup_box), sx, sy });
                }
                if (sub_box) {
                    double sy = max_dsc + gap + sub_box->ascent;
                    max_dsc = sy + sub_box->descent;
                    double sx = (total_w - sub_box->width) * 0.5;
                    box->children.push_back({ std::move(sub_box), sx, sy });
                }
                box->width   = total_w + px * 0.14;
                box->ascent  = max_asc;
                box->descent = max_dsc;
                return box;
            }

            double base_w = bbox->width;
            double base_asc = bbox->ascent;
            double base_dsc = bbox->descent;
            double scr_x = base_w + px * 0.04;
            double scr_w = 0.0;
            double max_asc = base_asc;
            double max_dsc = base_dsc;

            box->children.push_back({ std::move(bbox), 0.0, 0.0 });
            if (sup_box) {
                double sy = -(std::max(base_asc - 0.28 * px, 0.40 * px) + sup_box->descent * 0.5);
                max_asc = std::max(max_asc, -sy + sup_box->ascent);
                scr_w = std::max(scr_w, sup_box->width);
                box->children.push_back({ std::move(sup_box), scr_x, sy });
            }
            if (sub_box) {
                double sy = std::max(base_dsc + 0.12 * px, 0.24 * px) + sub_box->ascent * 0.35;
                max_dsc = std::max(max_dsc, sy + sub_box->descent);
                scr_w = std::max(scr_w, sub_box->width);
                box->children.push_back({ std::move(sub_box), scr_x, sy });
            }
            box->width   = scr_x + scr_w + px * 0.04;
            box->ascent  = max_asc;
            box->descent = max_dsc;
            return box;
        }

        case NodeKind::Delim: {
            auto ibox = LayoutNode(cr, node->base.get(), px, display);
            double total_h = ibox->ascent + ibox->descent;
            double delim_px = std::max(px, total_h * 0.92);
            double lw = node->left_delim.empty() ? 0.0 : delim_px * 0.36;
            double rw = node->right_delim.empty() ? 0.0 : delim_px * 0.36;
            box->width = lw + ibox->width + rw + px * 0.12;
            box->ascent = std::max(ibox->ascent, delim_px * 0.60);
            box->descent = std::max(ibox->descent, delim_px * 0.25);
            box->font_px = delim_px;
            box->children.push_back({ std::move(ibox), lw + px * 0.06, 0.0 });
            return box;
        }

        case NodeKind::Accent: {
            auto ibox = LayoutNode(cr, node->base.get(), px, display);
            double gap = px * 0.14;
            box->width = ibox->width;
            box->ascent = ibox->ascent + gap + px * 0.18;
            box->descent = ibox->descent;
            box->rule_y = -(ibox->ascent + gap);
            box->rule_h = std::max(1.0, px * 0.055);
            box->children.push_back({ std::move(ibox), 0.0, 0.0 });
            return box;
        }
    }
    return box;
}

void DrawBox(cairo_t* cr, const LayoutBox* box, double x, double baseline_y) {
    if (!box || !box->node) return;
    const MathNode* node = box->node;

    switch (node->kind) {
        case NodeKind::Space:
            break;

        case NodeKind::Text: {
            if (node->text.empty()) break;
            PangoLayout* layout = pango_cairo_create_layout(cr);
            PangoFontDescription* desc = MakeMathFont(box->font_px, node->style);
            pango_layout_set_font_description(layout, desc);
            pango_layout_set_text(layout, node->text.c_str(), -1);

            if (node->is_big_op) {
                PangoRectangle ink{};
                pango_layout_get_extents(layout, &ink, nullptr);
                double ink_center = (static_cast<double>(ink.y) + static_cast<double>(ink.height) * 0.5) / PANGO_SCALE;
                double axis_y = baseline_y - 0.28 * (box->font_px / (box->display ? 1.62 : 1.24));
                cairo_move_to(cr, x + box->ink_offset_x, axis_y - ink_center);
            } else {
                cairo_move_to(cr, x + box->ink_offset_x, baseline_y - box->pango_baseline);
            }
            pango_cairo_show_layout(cr, layout);

            pango_font_description_free(desc);
            g_object_unref(layout);
            break;
        }

        case NodeKind::Row:
        case NodeKind::Script:
            for (const auto& c : box->children) {
                DrawBox(cr, c.box.get(), x + c.x, baseline_y + c.baseline_y);
            }
            break;

        case NodeKind::Frac: {
            double pad = box->font_px * 0.06;
            cairo_rectangle(cr, x + pad, baseline_y + box->rule_y - box->rule_h * 0.5,
                            box->width - pad * 2.0, box->rule_h);
            cairo_fill(cr);
            for (const auto& c : box->children) {
                DrawBox(cr, c.box.get(), x + c.x, baseline_y + c.baseline_y);
            }
            break;
        }

        case NodeKind::Sqrt: {
            const auto& inner = box->children.back();
            double rad_left = x + inner.x - box->rad_w - box->font_px * 0.08;
            double bar_y = baseline_y + box->rule_y;
            double bottom_y = baseline_y + inner.box->descent + box->font_px * 0.04;
            double mid_y = baseline_y - inner.box->ascent * 0.30;

            cairo_save(cr);
            cairo_set_line_width(cr, box->rule_h * 1.15);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_SQUARE);
            cairo_move_to(cr, rad_left, mid_y + box->font_px * 0.08);
            cairo_line_to(cr, rad_left + box->rad_w * 0.24, mid_y);
            cairo_line_to(cr, rad_left + box->rad_w * 0.52, bottom_y);
            cairo_line_to(cr, rad_left + box->rad_w, bar_y);
            cairo_line_to(cr, x + box->width - box->font_px * 0.08, bar_y);
            cairo_stroke(cr);
            cairo_restore(cr);

            for (const auto& c : box->children) {
                DrawBox(cr, c.box.get(), x + c.x, baseline_y + c.baseline_y);
            }
            break;
        }

        case NodeKind::Delim: {
            auto draw_d = [&](const std::string& s, double dx) {
                if (s.empty()) return;
                PangoLayout* layout = pango_cairo_create_layout(cr);
                PangoFontDescription* desc = MakeMathFont(box->font_px, MathStyle::Upright);
                pango_layout_set_font_description(layout, desc);
                pango_layout_set_text(layout, s.c_str(), -1);
                PangoRectangle ink{};
                pango_layout_get_extents(layout, &ink, nullptr);
                double ink_center = (static_cast<double>(ink.y) + static_cast<double>(ink.height) * 0.5) / PANGO_SCALE;
                double mid_y = baseline_y - (box->ascent - box->descent) * 0.5;
                cairo_move_to(cr, dx, mid_y - ink_center);
                pango_cairo_show_layout(cr, layout);
                pango_font_description_free(desc);
                g_object_unref(layout);
            };
            draw_d(node->left_delim, x);
            for (const auto& c : box->children) {
                DrawBox(cr, c.box.get(), x + c.x, baseline_y + c.baseline_y);
            }
            if (!node->right_delim.empty()) {
                draw_d(node->right_delim, x + box->width - box->font_px * 0.36);
            }
            break;
        }

        case NodeKind::Accent: {
            for (const auto& c : box->children) {
                DrawBox(cr, c.box.get(), x + c.x, baseline_y + c.baseline_y);
            }
            double ay = baseline_y + box->rule_y;
            cairo_save(cr);
            cairo_set_line_width(cr, box->rule_h);
            if (node->text == "bar" || node->text == "overline") {
                cairo_move_to(cr, x, ay);
                cairo_line_to(cr, x + box->width, ay);
                cairo_stroke(cr);
            } else if (node->text == "hat") {
                double cx = x + box->width * 0.5;
                double hw = std::min(box->width * 0.45, box->font_px * 0.35);
                cairo_move_to(cr, cx - hw, ay + box->font_px * 0.08);
                cairo_line_to(cr, cx, ay - box->font_px * 0.10);
                cairo_line_to(cr, cx + hw, ay + box->font_px * 0.08);
                cairo_stroke(cr);
            } else if (node->text == "vec") {
                cairo_move_to(cr, x, ay);
                cairo_line_to(cr, x + box->width, ay);
                cairo_line_to(cr, x + box->width - box->font_px * 0.16, ay - box->font_px * 0.10);
                cairo_stroke(cr);
            }
            cairo_restore(cr);
            break;
        }
    }
}

cairo_status_t WritePngToVec(void* closure, const unsigned char* data, unsigned int length) {
    auto* vec = static_cast<std::vector<uint8_t>*>(closure);
    vec->insert(vec->end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}

} // namespace

bool BURNMAIL_CALL RenderLatexToPng(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
) {
    if (!latex_utf8 || latex_len == 0 || !out_png) return false;
    MathRenderConfig cfg{};
    if (user_data) cfg = *static_cast<const MathRenderConfig*>(user_data);

    LatexParser parser(std::string_view(latex_utf8, latex_len));
    auto ast = parser.Parse();
    if (!ast) return false;

    // Measurement context
    cairo_surface_t* dummy = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t* mcr = cairo_create(dummy);
    double base_px = is_display ? (cfg.base_font_px * 1.18) : cfg.base_font_px;
    auto box = LayoutNode(mcr, ast.get(), base_px, is_display);
    cairo_destroy(mcr);
    cairo_surface_destroy(dummy);

    if (!box || box->width <= 0.5) return false;

    constexpr double kScale = 2.0; // 2x HiDPI retina rendering
    double pad_x = is_display ? 8.0 : 3.0;
    double pad_y = is_display ? 5.0 : 2.0;

    double log_w = std::ceil(box->width + pad_x * 2.0);
    double log_h = std::ceil(box->ascent + box->descent + pad_y * 2.0);
    int pix_w = std::max(2, static_cast<int>(std::ceil(log_w * kScale)));
    int pix_h = std::max(2, static_cast<int>(std::ceil(log_h * kScale)));

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pix_w, pix_h);
    cairo_t* cr = cairo_create(surf);
    cairo_scale(cr, kScale, kScale);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

    if (cfg.dark_theme) {
        cairo_set_source_rgba(cr, 0.945, 0.945, 0.945, 1.0); // #F1F1F1 crisp dark-mode ink
    } else {
        cairo_set_source_rgba(cr, 0.118, 0.118, 0.118, 1.0); // #1E1E1E crisp light-mode ink
    }

    DrawBox(cr, box.get(), pad_x, pad_y + box->ascent);
    cairo_destroy(cr);

    std::vector<uint8_t> png_data;
    png_data.reserve(4096);
    cairo_status_t st = cairo_surface_write_to_png_stream(surf, &WritePngToVec, &png_data);
    cairo_surface_destroy(surf);

    if (st != CAIRO_STATUS_SUCCESS || png_data.empty()) return false;

    auto* buf = static_cast<uint8_t*>(std::malloc(png_data.size()));
    if (!buf) return false;
    std::memcpy(buf, png_data.data(), png_data.size());

    out_png->png_bytes      = buf;
    out_png->png_len        = png_data.size();
    out_png->display_width  = static_cast<float>(log_w);
    out_png->display_height = static_cast<float>(log_h);
    // Negative CSS vertical-align lowers bottom edge below text baseline so formula baseline aligns exactly!
    out_png->baseline_px    = is_display ? 0.0f : static_cast<float>(-(box->descent + pad_y));
    return true;
}

} // namespace BurnMail::Gnome
