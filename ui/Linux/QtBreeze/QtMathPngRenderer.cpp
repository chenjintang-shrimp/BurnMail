#include "QtMathPngRenderer.h"

#include <QBuffer>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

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

namespace BurnMail::QtBreeze {
namespace {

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
    std::unique_ptr<MathNode> num, den, base, sup, sub;
};

const std::unordered_map<std::string_view, std::string>& SymbolMap() {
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
        {"le", "≤"}, {"leq", "≤"}, {"ge", "≥"}, {"geq", "≥"},
        {"neq", "≠"}, {"ne", "≠"}, {"approx", "≈"}, {"equiv", "≡"},
        {"sim", "∼"}, {"simeq", "≃"}, {"cong", "≅"}, {"propto", "∝"},
        {"in", "∈"}, {"notin", "∉"}, {"subset", "⊂"}, {"subseteq", "⊆"},
        {"cup", "∪"}, {"cap", "∩"}, {"emptyset", "∅"}, {"varnothing", "∅"},
        {"forall", "∀"}, {"exists", "∃"}, {"neg", "¬"}, {"land", "∧"}, {"lor", "∨"},
        {"to", "→"}, {"rightarrow", "→"}, {"leftarrow", "←"}, {"leftrightarrow", "↔"},
        {"Rightarrow", "⇒"}, {"Leftarrow", "⇐"}, {"Leftrightarrow", "⇔"}, {"mapsto", "↦"},
        {"infty", "∞"}, {"partial", "∂"}, {"nabla", "∇"}, {"cdots", "⋯"}, {"ldots", "…"}, {"dots", "…"},
    };
    return kSyms;
}

bool IsUprightSym(std::string_view cmd) {
    static const std::unordered_set<std::string_view> kUp = {
        "Gamma", "Delta", "Theta", "Lambda", "Xi", "Pi", "Sigma", "Upsilon", "Phi", "Psi", "Omega",
        "pm", "mp", "times", "div", "cdot", "le", "leq", "ge", "geq", "neq", "ne",
        "approx", "equiv", "sim", "simeq", "cong", "propto", "in", "notin", "subset", "subseteq",
        "cup", "cap", "emptyset", "varnothing", "forall", "exists", "neg", "land", "lor",
        "to", "rightarrow", "leftarrow", "leftrightarrow", "Rightarrow", "Leftarrow", "Leftrightarrow", "mapsto",
        "infty", "partial", "nabla", "cdots", "ldots", "dots"
    };
    return kUp.count(cmd) != 0;
}

bool IsBinCmd(std::string_view cmd) {
    static const std::unordered_set<std::string_view> kBin = {
        "pm", "mp", "times", "div", "cdot", "le", "leq", "ge", "geq", "neq", "ne",
        "approx", "equiv", "sim", "simeq", "cong", "propto", "in", "notin", "subset", "subseteq",
        "cup", "cap", "land", "lor", "to", "rightarrow", "leftarrow", "leftrightarrow",
        "Rightarrow", "Leftarrow", "Leftrightarrow", "mapsto"
    };
    return kBin.count(cmd) != 0;
}

class LatexParser {
public:
    explicit LatexParser(std::string_view src) : src_(src) {}
    std::unique_ptr<MathNode> Parse() { return ParseRow('\0', false); }

private:
    void SkipSpaces() { while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_; }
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
        std::string out; int d = 1;
        while (pos_ < src_.size() && d > 0) {
            char c = src_[pos_++];
            if (c == '{') ++d;
            else if (c == '}') { if (--d == 0) break; }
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
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Frac;
                n->num = ParseGroupOrAtom(); n->den = ParseGroupOrAtom(); return n;
            }
            if (cmd == "sqrt") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Sqrt;
                SkipSpaces();
                if (pos_ < src_.size() && src_[pos_] == '[') { ++pos_; n->sup = ParseRow(']', false); }
                n->base = ParseGroupOrAtom(); return n;
            }
            if (cmd == "left") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Delim;
                n->left_delim = ReadDelim(); n->base = ParseRow('\0', true); n->right_delim = ReadDelim(); return n;
            }
            if (cmd == "text" || cmd == "mathrm" || cmd == "operatorname") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = ReadRawBrace(); return n;
            }
            if (cmd == "mathbf" || cmd == "boldsymbol" || cmd == "bm") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text; n->style = MathStyle::Bold; n->text = ReadRawBrace(); return n;
            }
            if (cmd == "mathbb") {
                std::string arg = ReadRawBrace();
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text; n->style = MathStyle::Upright;
                if (arg == "R") n->text = "ℝ"; else if (arg == "N") n->text = "ℕ"; else if (arg == "Z") n->text = "ℤ";
                else if (arg == "Q") n->text = "ℚ"; else if (arg == "C") n->text = "ℂ"; else { n->style = MathStyle::Bold; n->text = arg; }
                return n;
            }
            if (cmd == "hat" || cmd == "bar" || cmd == "overline" || cmd == "vec") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Accent; n->text = cmd; n->base = ParseGroupOrAtom(); return n;
            }
            if (cmd == "sum" || cmd == "prod" || cmd == "int" || cmd == "iint" || cmd == "oint") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text; n->style = MathStyle::Operator; n->is_big_op = true;
                if (cmd == "sum") { n->text = "∑"; n->limits_above_below = true; }
                else if (cmd == "prod") { n->text = "∏"; n->limits_above_below = true; }
                else if (cmd == "int") { n->text = "∫"; }
                else if (cmd == "iint") { n->text = "∬"; }
                else { n->text = "∮"; }
                return n;
            }
            if (cmd == "lim" || cmd == "max" || cmd == "min" || cmd == "sup" || cmd == "inf") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text; n->style = MathStyle::Upright; n->text = cmd; n->limits_above_below = true; return n;
            }
            if (cmd == "," || cmd == ":" || cmd == ";" || cmd == " " || cmd == "quad" || cmd == "qquad" || cmd == "!") {
                auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Space;
                if (cmd == ",") n->space_em = 0.17f; else if (cmd == ":") n->space_em = 0.22f;
                else if (cmd == ";" || cmd == " ") n->space_em = 0.28f;
                else if (cmd == "quad") n->space_em = 0.9f; else if (cmd == "qquad") n->space_em = 1.6f;
                else n->space_em = -0.10f;
                return n;
            }
            if (cmd == "displaystyle" || cmd == "textstyle" || cmd == "big" || cmd == "Big" || cmd == "limits") {
                return std::make_unique<MathNode>();
            }
            auto it = SymbolMap().find(cmd);
            auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text;
            if (it != SymbolMap().end()) {
                n->text = it->second; n->style = IsUprightSym(cmd) ? MathStyle::Upright : MathStyle::Italic; n->is_binary_op = IsBinCmd(cmd);
            } else { n->text = cmd; n->style = MathStyle::Upright; }
            return n;
        }
        ++pos_;
        auto n = std::make_unique<MathNode>(); n->kind = NodeKind::Text;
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
            auto sc = std::make_unique<MathNode>(); sc->kind = NodeKind::Script;
            sc->base = std::move(atom); sc->sup = std::move(sup); sc->sub = std::move(sub); return sc;
        }
        return atom;
    }
    std::unique_ptr<MathNode> ParseRow(char stop_char, bool stop_on_right) {
        auto row = std::make_unique<MathNode>(); row->kind = NodeKind::Row;
        while (pos_ < src_.size()) {
            SkipSpaces();
            if (pos_ >= src_.size()) break;
            if (stop_char != '\0' && src_[pos_] == stop_char) { ++pos_; break; }
            if (stop_on_right && src_.compare(pos_, 6, "\\right") == 0 &&
                (pos_ + 6 >= src_.size() || !std::isalpha(static_cast<unsigned char>(src_[pos_ + 6])))) { pos_ += 6; break; }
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
    double rule_y = 0.0, rule_h = 0.0, rad_w = 0.0;
    struct Child { std::unique_ptr<LayoutBox> box; double x = 0.0; double by = 0.0; };
    std::vector<Child> children;
};

QFont MakeQtMathFont(double px, MathStyle style) {
    QFont f(QStringLiteral("Noto Serif"));
    f.setStyleHint(QFont::Serif);
    f.setPixelSize(std::max(8, static_cast<int>(std::round(px))));
    f.setItalic(style == MathStyle::Italic);
    f.setBold(style == MathStyle::Bold);
    return f;
}

std::unique_ptr<LayoutBox> LayoutNodeQt(const MathNode* node, double px, bool display) {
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
            QFont f = MakeQtMathFont(eff, node->style);
            QFontMetricsF fm(f);
            QString qs = QString::fromUtf8(node->text.c_str());
            QRectF br = fm.tightBoundingRect(qs);
            box->width = std::max(fm.horizontalAdvance(qs), br.right()) + (node->style == MathStyle::Italic ? eff * 0.06 : 0.0);
            double raw_asc = std::max(eff * 0.55, -br.top());
            double raw_dsc = std::max(eff * 0.14, br.bottom());
            if (node->is_big_op) {
                double tot = raw_asc + raw_dsc; double axis = 0.28 * px;
                box->ascent = axis + tot * 0.5; box->descent = std::max(0.0, tot * 0.5 - axis);
            } else { box->ascent = raw_asc; box->descent = raw_dsc; }
            return box;
        }
        case NodeKind::Row: {
            double cx = 0.0, masc = 0.0, mdsc = 0.0;
            for (size_t i = 0; i < node->children.size(); ++i) {
                const auto* ch = node->children[i].get();
                auto cb = LayoutNodeQt(ch, px, display);
                if (cb->width <= 0.0 && cb->ascent <= 0.0 && ch->kind != NodeKind::Space) continue;
                bool prev_ok = false;
                if (i > 0) {
                    const auto* pr = node->children[i - 1].get();
                    prev_ok = !(pr->kind == NodeKind::Text && (pr->is_binary_op || pr->text == "(" || pr->text == "[" || pr->text == ","));
                }
                bool is_bin = (ch->kind == NodeKind::Text && ch->is_binary_op && prev_ok);
                bool is_com = (ch->kind == NodeKind::Text && (ch->text == "," || ch->text == ";"));
                if (is_bin) cx += px * 0.22;
                double px0 = cx; cx += cb->width;
                if (is_bin) cx += px * 0.22; else if (is_com) cx += px * 0.16;
                masc = std::max(masc, cb->ascent); mdsc = std::max(mdsc, cb->descent);
                box->children.push_back({ std::move(cb), px0, 0.0 });
            }
            box->width = cx; box->ascent = masc; box->descent = mdsc;
            return box;
        }
        case NodeKind::Frac: {
            double sub_px = display ? px * 0.86 : px * 0.72;
            auto nb = LayoutNodeQt(node->num.get(), sub_px, false);
            auto db = LayoutNodeQt(node->den.get(), sub_px, false);
            double axis = 0.28 * px, rh = std::max(1.1, px * 0.062);
            double gn = display ? px * 0.16 : px * 0.12, gd = display ? px * 0.18 : px * 0.13;
            double tw = std::max(nb->width, db->width) + px * 0.28;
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
            auto ib = LayoutNodeQt(node->base.get(), px, display);
            double rh = std::max(1.0, px * 0.058), tg = px * 0.22, rw = px * 0.58, ie = 0.0;
            std::unique_ptr<LayoutBox> idx;
            if (node->sup) { idx = LayoutNodeQt(node->sup.get(), px * 0.58, false); ie = std::max(0.0, idx->width - rw * 0.45); }
            box->rule_y = -(ib->ascent + tg); box->rule_h = rh; box->rad_w = rw;
            double ix = ie + rw + px * 0.08;
            box->width = ix + ib->width + px * 0.12; box->ascent = ib->ascent + tg + rh; box->descent = ib->descent + px * 0.06;
            if (idx) { double iby = -(ib->ascent * 0.48 + idx->descent); box->ascent = std::max(box->ascent, -iby + idx->ascent); box->children.push_back({ std::move(idx), ie, iby }); }
            box->children.push_back({ std::move(ib), ix, 0.0 });
            return box;
        }
        case NodeKind::Script: {
            auto bb = LayoutNodeQt(node->base.get(), px, display);
            double spx = std::max(8.5, px * 0.68);
            auto supb = node->sup ? LayoutNodeQt(node->sup.get(), spx, false) : nullptr;
            auto subb = node->sub ? LayoutNodeQt(node->sub.get(), spx, false) : nullptr;
            if (display && node->base && node->base->limits_above_below) {
                double tw = bb->width;
                if (supb) tw = std::max(tw, supb->width);
                if (subb) tw = std::max(tw, subb->width);
                double gap = px * 0.14, masc = bb->ascent, mdsc = bb->descent;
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
            auto ib = LayoutNodeQt(node->base.get(), px, display);
            double dpx = std::max(px, (ib->ascent + ib->descent) * 0.92);
            double lw = node->left_delim.empty() ? 0.0 : dpx * 0.36;
            double rw = node->right_delim.empty() ? 0.0 : dpx * 0.36;
            box->width = lw + ib->width + rw + px * 0.12;
            box->ascent = std::max(ib->ascent, dpx * 0.60); box->descent = std::max(ib->descent, dpx * 0.25); box->font_px = dpx;
            box->children.push_back({ std::move(ib), lw + px * 0.06, 0.0 });
            return box;
        }
        case NodeKind::Accent: {
            auto ib = LayoutNodeQt(node->base.get(), px, display);
            double gap = px * 0.14;
            box->width = ib->width; box->ascent = ib->ascent + gap + px * 0.18; box->descent = ib->descent;
            box->rule_y = -(ib->ascent + gap); box->rule_h = std::max(1.0, px * 0.055);
            box->children.push_back({ std::move(ib), 0.0, 0.0 });
            return box;
        }
    }
    return box;
}

void DrawBoxQt(QPainter& p, const QColor& ink, const LayoutBox* box, double x, double by) {
    if (!box || !box->node) return;
    const MathNode* n = box->node;
    switch (n->kind) {
        case NodeKind::Space: break;
        case NodeKind::Text: {
            if (n->text.empty()) break;
            QFont f = MakeQtMathFont(box->font_px, n->style);
            p.setFont(f);
            p.setPen(ink);
            QString qs = QString::fromUtf8(n->text.c_str());
            if (n->is_big_op) {
                QFontMetricsF fm(f);
                QRectF br = fm.tightBoundingRect(qs);
                double axis_y = by - 0.28 * (box->font_px / (box->display ? 1.62 : 1.24));
                p.drawText(QPointF(x, axis_y - br.center().y()), qs);
            } else {
                p.drawText(QPointF(x, by), qs);
            }
            break;
        }
        case NodeKind::Row:
        case NodeKind::Script:
            for (const auto& c : box->children) DrawBoxQt(p, ink, c.box.get(), x + c.x, by + c.by);
            break;
        case NodeKind::Frac: {
            double pad = box->font_px * 0.06;
            p.fillRect(QRectF(x + pad, by + box->rule_y - box->rule_h * 0.5, box->width - pad * 2.0, box->rule_h), ink);
            for (const auto& c : box->children) DrawBoxQt(p, ink, c.box.get(), x + c.x, by + c.by);
            break;
        }
        case NodeKind::Sqrt: {
            const auto& inner = box->children.back();
            double rl = x + inner.x - box->rad_w - box->font_px * 0.08;
            double bar_y = by + box->rule_y;
            double bot_y = by + inner.box->descent + box->font_px * 0.04;
            double mid_y = by - inner.box->ascent * 0.30;
            QPainterPath path;
            path.moveTo(rl, mid_y + box->font_px * 0.08);
            path.lineTo(rl + box->rad_w * 0.24, mid_y);
            path.lineTo(rl + box->rad_w * 0.52, bot_y);
            path.lineTo(rl + box->rad_w, bar_y);
            path.lineTo(x + box->width - box->font_px * 0.08, bar_y);
            p.setPen(QPen(ink, box->rule_h * 1.15, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            for (const auto& c : box->children) DrawBoxQt(p, ink, c.box.get(), x + c.x, by + c.by);
            break;
        }
        case NodeKind::Delim: {
            auto draw_d = [&](const std::string& s, double dx) {
                if (s.empty()) return;
                QFont f = MakeQtMathFont(box->font_px, MathStyle::Upright);
                p.setFont(f); p.setPen(ink);
                QString qs = QString::fromUtf8(s.c_str());
                QRectF br = QFontMetricsF(f).tightBoundingRect(qs);
                double mid_y = by - (box->ascent - box->descent) * 0.5;
                p.drawText(QPointF(dx, mid_y - br.center().y()), qs);
            };
            draw_d(n->left_delim, x);
            for (const auto& c : box->children) DrawBoxQt(p, ink, c.box.get(), x + c.x, by + c.by);
            if (!n->right_delim.empty()) draw_d(n->right_delim, x + box->width - box->font_px * 0.36);
            break;
        }
        case NodeKind::Accent: {
            for (const auto& c : box->children) DrawBoxQt(p, ink, c.box.get(), x + c.x, by + c.by);
            double ay = by + box->rule_y;
            p.setPen(QPen(ink, box->rule_h));
            if (n->text == "bar" || n->text == "overline") p.drawLine(QPointF(x, ay), QPointF(x + box->width, ay));
            else if (n->text == "hat") {
                double cx = x + box->width * 0.5, hw = std::min(box->width * 0.45, box->font_px * 0.35);
                p.drawLine(QPointF(cx - hw, ay + box->font_px * 0.08), QPointF(cx, ay - box->font_px * 0.10));
                p.drawLine(QPointF(cx, ay - box->font_px * 0.10), QPointF(cx + hw, ay + box->font_px * 0.08));
            } else if (n->text == "vec") {
                p.drawLine(QPointF(x, ay), QPointF(x + box->width, ay));
                p.drawLine(QPointF(x + box->width, ay), QPointF(x + box->width - box->font_px * 0.16, ay - box->font_px * 0.10));
            }
            break;
        }
    }
}

} // namespace

bool BURNMAIL_CALL RenderLatexToPngQt(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
) {
    if (!latex_utf8 || latex_len == 0 || !out_png) return false;
    QtMathRenderConfig cfg{};
    if (user_data) cfg = *static_cast<const QtMathRenderConfig*>(user_data);

    LatexParser parser(std::string_view(latex_utf8, latex_len));
    auto ast = parser.Parse();
    if (!ast) return false;

    double base_px = is_display ? (cfg.base_font_px * 1.18) : cfg.base_font_px;
    auto box = LayoutNodeQt(ast.get(), base_px, is_display);
    if (!box || box->width <= 0.5) return false;

    constexpr double kScale = 2.0;
    double pad_x = is_display ? 8.0 : 3.0;
    double pad_y = is_display ? 5.0 : 2.0;
    double log_w = std::ceil(box->width + pad_x * 2.0);
    double log_h = std::ceil(box->ascent + box->descent + pad_y * 2.0);
    int pix_w = std::max(2, static_cast<int>(std::ceil(log_w * kScale)));
    int pix_h = std::max(2, static_cast<int>(std::ceil(log_h * kScale)));

    QImage img(pix_w, pix_h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.scale(kScale, kScale);
    QColor ink = cfg.dark_theme ? QColor(0xF1, 0xF1, 0xF1) : QColor(0x1E, 0x1E, 0x1E);
    DrawBoxQt(p, ink, box.get(), pad_x, pad_y + box->ascent);
    p.end();

    QByteArray png_bytes;
    QBuffer buffer(&png_bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!img.save(&buffer, "PNG") || png_bytes.isEmpty()) return false;

    auto* raw = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(png_bytes.size())));
    if (!raw) return false;
    std::memcpy(raw, png_bytes.constData(), static_cast<size_t>(png_bytes.size()));

    out_png->png_bytes      = raw;
    out_png->png_len        = static_cast<size_t>(png_bytes.size());
    out_png->display_width  = static_cast<float>(log_w);
    out_png->display_height = static_cast<float>(log_h);
    out_png->baseline_px    = is_display ? 0.0f : static_cast<float>(-(box->descent + pad_y));
    return true;
}

} // namespace BurnMail::QtBreeze
