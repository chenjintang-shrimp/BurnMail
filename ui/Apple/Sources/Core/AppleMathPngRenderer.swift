import CBurnMailCore
import CoreGraphics
import CoreText
import Foundation
import ImageIO
import UniformTypeIdentifiers

/// Native Apple CoreGraphics + CoreText 2x Retina LaTeX-to-PNG math renderer.
/// Plugs directly into `bm_markdown_options_t.math_renderer` so inline `$...$`
/// and display `$$...$$` formulas render with real stacked fractions, vector
/// radicals, superscripts/subscripts, big-operator limits, and exact baselines.
public enum AppleMathPngRenderer {

    // MARK: - AST

    private enum NodeKind {
        case row([MathNode])
        case text(String, MathStyle, isBigOp: Bool, limitsAboveBelow: Bool, isBinaryOp: Bool)
        case frac(num: MathNode, den: MathNode)
        case sqrt(radicand: MathNode, index: MathNode?)
        case script(base: MathNode, sup: MathNode?, sub: MathNode?)
        case delim(left: String, body: MathNode, right: String)
        case accent(kind: String, body: MathNode)
        case space(em: CGFloat)
    }

    private enum MathStyle {
        case italic
        case upright
        case bold
        case op
    }

    private final class MathNode {
        let kind: NodeKind
        init(_ kind: NodeKind) { self.kind = kind }
    }

    private struct BoxMetrics {
        var width: CGFloat
        var ascent: CGFloat
        var descent: CGFloat
        var height: CGFloat { ascent + descent }
    }

    // MARK: - Symbol Tables

    private static let symbols: [String: String] = [
        "alpha": "α", "beta": "β", "gamma": "γ", "delta": "δ",
        "epsilon": "ϵ", "varepsilon": "ε", "zeta": "ζ", "eta": "η",
        "theta": "θ", "vartheta": "ϑ", "iota": "ι", "kappa": "κ",
        "lambda": "λ", "mu": "μ", "nu": "ν", "xi": "ξ",
        "pi": "π", "varpi": "ϖ", "rho": "ρ", "varrho": "ϱ",
        "sigma": "σ", "varsigma": "ς", "tau": "τ", "upsilon": "υ",
        "phi": "ϕ", "varphi": "φ", "chi": "χ", "psi": "ψ", "omega": "ω",
        "Gamma": "Γ", "Delta": "Δ", "Theta": "Θ", "Lambda": "Λ",
        "Xi": "Ξ", "Pi": "Π", "Sigma": "Σ", "Upsilon": "Υ",
        "Phi": "Φ", "Psi": "Ψ", "Omega": "Ω",
        "pm": "±", "mp": "∓", "times": "×", "div": "÷", "cdot": "·",
        "ast": "∗", "star": "⋆", "circ": "∘", "bullet": "•",
        "oplus": "⊕", "otimes": "⊗", "odot": "⊙",
        "le": "≤", "leq": "≤", "ge": "≥", "geq": "≥",
        "neq": "≠", "ne": "≠", "approx": "≈", "equiv": "≡",
        "sim": "∼", "simeq": "≃", "cong": "≅", "propto": "∝",
        "ll": "≪", "gg": "≫", "perp": "⊥", "parallel": "∥",
        "in": "∈", "notin": "∉", "ni": "∋",
        "subset": "⊂", "supset": "⊃", "subseteq": "⊆", "supseteq": "⊇",
        "cup": "∪", "cap": "∩", "setminus": "∖", "emptyset": "∅", "varnothing": "∅",
        "forall": "∀", "exists": "∃", "nexists": "∄", "neg": "¬", "lnot": "¬",
        "land": "∧", "wedge": "∧", "lor": "∨", "vee": "∨",
        "to": "→", "rightarrow": "→", "leftarrow": "←", "leftrightarrow": "↔",
        "Rightarrow": "⇒", "Leftarrow": "⇐", "Leftrightarrow": "⇔",
        "iff": "⟺", "implies": "⟹", "mapsto": "↦", "uparrow": "↑", "downarrow": "↓",
        "infty": "∞", "partial": "∂", "nabla": "∇", "therefore": "∴", "because": "∵",
        "cdots": "⋯", "ldots": "…", "dots": "…", "vdots": "⋮", "ddots": "⋱",
        "prime": "′", "angle": "∠", "degree": "°", "ell": "ℓ", "hbar": "ℏ",
        "Re": "ℜ", "Im": "ℑ", "aleph": "ℵ", "wp": "℘",
        "langle": "⟨", "rangle": "⟩", "lfloor": "⌊", "rfloor": "⌋",
        "lceil": "⌈", "rceil": "⌉", "vert": "|", "Vert": "‖", "mid": "|"
    ]

    private static let uprightCommands: Set<String> = [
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
    ]

    private static let binaryOps: Set<String> = [
        "pm", "mp", "times", "div", "cdot", "oplus", "otimes",
        "le", "leq", "ge", "geq", "neq", "ne", "approx", "equiv", "sim", "simeq", "cong", "propto",
        "ll", "gg", "in", "notin", "ni", "subset", "supset", "subseteq", "supseteq",
        "cup", "cap", "setminus", "land", "wedge", "lor", "vee",
        "to", "rightarrow", "leftarrow", "leftrightarrow", "Rightarrow", "Leftarrow", "Leftrightarrow",
        "iff", "implies", "mapsto", "mid"
    ]

    private static let namedFunctions: Set<String> = [
        "sin", "cos", "tan", "cot", "sec", "csc", "arcsin", "arccos", "arctan",
        "sinh", "cosh", "tanh", "log", "ln", "lg", "exp", "det", "dim", "ker",
        "deg", "gcd", "hom", "arg", "max", "min", "sup", "inf", "lim", "limsup", "liminf", "Pr", "mod"
    ]

    // MARK: - Parser

    private final class Parser {
        private let chars: [Character]
        private var pos: Int = 0

        init(_ src: String) {
            self.chars = Array(src)
        }

        func parse() -> MathNode {
            parseRow(stopChar: nil, stopAtRight: false)
        }

        private func skipSpaces() {
            while pos < chars.count && chars[pos].isWhitespace {
                pos += 1
            }
        }

        private func readCommandName() -> String {
            guard pos < chars.count else { return "" }
            if !chars[pos].isLetter {
                let ch = chars[pos]
                pos += 1
                return String(ch)
            }
            let start = pos
            while pos < chars.count && chars[pos].isLetter {
                pos += 1
            }
            return String(chars[start..<pos])
        }

        private func readRawBraceText() -> String {
            skipSpaces()
            guard pos < chars.count else { return "" }
            if chars[pos] != "{" {
                let ch = chars[pos]
                pos += 1
                return String(ch)
            }
            pos += 1
            var out = ""
            var depth = 1
            while pos < chars.count && depth > 0 {
                let ch = chars[pos]
                pos += 1
                if ch == "{" { depth += 1 }
                else if ch == "}" {
                    depth -= 1
                    if depth == 0 { break }
                }
                out.append(ch)
            }
            return out
        }

        private func readDelimToken() -> String {
            skipSpaces()
            guard pos < chars.count else { return "" }
            if chars[pos] == "\\" {
                pos += 1
                let cmd = readCommandName()
                if cmd == "{" || cmd == "}" { return cmd }
                if cmd == "|" { return "‖" }
                return symbols[cmd] ?? ""
            }
            let ch = chars[pos]
            pos += 1
            return ch == "." ? "" : String(ch)
        }

        private func parseGroupOrAtom() -> MathNode {
            skipSpaces()
            guard pos < chars.count else { return MathNode(.row([])) }
            if chars[pos] == "{" {
                pos += 1
                return parseRow(stopChar: "}", stopAtRight: false)
            }
            return parsePrimary() ?? MathNode(.row([]))
        }

        private func parsePrimary() -> MathNode? {
            skipSpaces()
            guard pos < chars.count else { return nil }
            let c = chars[pos]

            if c == "{" {
                pos += 1
                return parseRow(stopChar: "}", stopAtRight: false)
            }

            if c == "\\" {
                pos += 1
                let cmd = readCommandName()
                if cmd.isEmpty { return nil }

                if cmd == "frac" || cmd == "dfrac" || cmd == "tfrac" {
                    let num = parseGroupOrAtom()
                    let den = parseGroupOrAtom()
                    return MathNode(.frac(num: num, den: den))
                }
                if cmd == "sqrt" {
                    skipSpaces()
                    var idx: MathNode?
                    if pos < chars.count && chars[pos] == "[" {
                        pos += 1
                        idx = parseRow(stopChar: "]", stopAtRight: false)
                    }
                    let rad = parseGroupOrAtom()
                    return MathNode(.sqrt(radicand: rad, index: idx))
                }
                if cmd == "left" {
                    let leftD = readDelimToken()
                    let body = parseRow(stopChar: nil, stopAtRight: true)
                    let rightD = readDelimToken()
                    return MathNode(.delim(left: leftD, body: body, right: rightD))
                }
                if cmd == "text" || cmd == "mathrm" || cmd == "operatorname" {
                    return MathNode(.text(readRawBraceText(), .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                }
                if cmd == "mathbf" || cmd == "boldsymbol" || cmd == "bm" {
                    return MathNode(.text(readRawBraceText(), .bold, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                }
                if cmd == "mathbb" {
                    let arg = readRawBraceText()
                    let mapped: String
                    switch arg {
                    case "R": mapped = "ℝ"
                    case "N": mapped = "ℕ"
                    case "Z": mapped = "ℤ"
                    case "Q": mapped = "ℚ"
                    case "C": mapped = "ℂ"
                    case "E": mapped = "𝔼"
                    case "P": mapped = "ℙ"
                    default: mapped = arg
                    }
                    return MathNode(.text(mapped, .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                }
                if cmd == "hat" || cmd == "bar" || cmd == "overline" || cmd == "vec" || cmd == "tilde" {
                    return MathNode(.accent(kind: cmd, body: parseGroupOrAtom()))
                }
                let bigOps: [String: (String, Bool)] = [
                    "sum": ("∑", true), "prod": ("∏", true), "coprod": ("∐", true),
                    "bigcup": ("⋃", true), "bigcap": ("⋂", true),
                    "int": ("∫", false), "iint": ("∬", false), "iiint": ("∭", false), "oint": ("∮", false)
                ]
                if let (sym, aboveBelow) = bigOps[cmd] {
                    return MathNode(.text(sym, .op, isBigOp: true, limitsAboveBelow: aboveBelow, isBinaryOp: false))
                }
                if cmd == "lim" || cmd == "limsup" || cmd == "liminf" || cmd == "sup" || cmd == "inf" || cmd == "max" || cmd == "min" {
                    return MathNode(.text(cmd, .upright, isBigOp: false, limitsAboveBelow: true, isBinaryOp: false))
                }
                if cmd == "," { return MathNode(.space(em: 0.17)) }
                if cmd == ":" { return MathNode(.space(em: 0.22)) }
                if cmd == ";" || cmd == " " { return MathNode(.space(em: 0.28)) }
                if cmd == "quad" { return MathNode(.space(em: 0.9)) }
                if cmd == "qquad" { return MathNode(.space(em: 1.6)) }
                if cmd == "!" { return MathNode(.space(em: -0.1)) }
                if cmd == "limits" || cmd == "nolimits" || cmd == "displaystyle" || cmd == "textstyle" {
                    return MathNode(.space(em: 0))
                }
                if namedFunctions.contains(cmd) {
                    return MathNode(.text(cmd, .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                }
                if let sym = symbols[cmd] {
                    let style: MathStyle = uprightCommands.contains(cmd) ? .upright : .italic
                    return MathNode(.text(sym, style, isBigOp: false, limitsAboveBelow: false, isBinaryOp: binaryOps.contains(cmd)))
                }
                if cmd == "{" || cmd == "}" || cmd == "%" || cmd == "_" || cmd == "#" || cmd == "&" {
                    return MathNode(.text(cmd, .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                }
                return MathNode(.text(cmd, .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
            }

            // Regular characters
            pos += 1
            if c.isNumber {
                var num = String(c)
                while pos < chars.count && (chars[pos].isNumber || chars[pos] == ".") {
                    num.append(chars[pos])
                    pos += 1
                }
                return MathNode(.text(num, .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
            }
            if c.isLetter {
                return MathNode(.text(String(c), .italic, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
            }
            if c == "-" {
                return MathNode(.text("−", .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: true))
            }
            let isBin = (c == "+" || c == "=" || c == "<" || c == ">")
            return MathNode(.text(String(c), .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: isBin))
        }

        private func parseRow(stopChar: Character?, stopAtRight: Bool) -> MathNode {
            var items: [MathNode] = []
            while pos < chars.count {
                skipSpaces()
                guard pos < chars.count else { break }
                if let sc = stopChar, chars[pos] == sc {
                    pos += 1
                    break
                }
                if stopAtRight && chars[pos] == "\\" {
                    let saved = pos
                    pos += 1
                    let cmd = readCommandName()
                    if cmd == "right" { break }
                    pos = saved
                }

                guard var atom = parsePrimary() else { break }

                var sup: MathNode?
                var sub: MathNode?
                while pos < chars.count {
                    skipSpaces()
                    guard pos < chars.count else { break }
                    if chars[pos] == "^" {
                        pos += 1
                        sup = parseGroupOrAtom()
                    } else if chars[pos] == "_" {
                        pos += 1
                        sub = parseGroupOrAtom()
                    } else if chars[pos] == "'" {
                        pos += 1
                        let prime = MathNode(.text("′", .upright, isBigOp: false, limitsAboveBelow: false, isBinaryOp: false))
                        if let existing = sup {
                            sup = MathNode(.row([existing, prime]))
                        } else {
                            sup = prime
                        }
                    } else {
                        break
                    }
                }
                if sup != nil || sub != nil {
                    atom = MathNode(.script(base: atom, sup: sup, sub: sub))
                }
                items.append(atom)
            }
            return items.count == 1 ? items[0] : MathNode(.row(items))
        }
    }

    // MARK: - CoreText Font & Layout Engine

    private static func makeFont(size: CGFloat, style: MathStyle) -> CTFont {
        let clamped = max(8.0, size)
        let baseName: CFString
        switch style {
        case .italic:
            // Georgia Italic / Times New Roman Italic gives authentic TeX math letterforms
            let f = CTFontCreateWithName("Georgia-Italic" as CFString, clamped, nil)
            return f
        case .bold:
            baseName = "Georgia-Bold" as CFString
        case .op:
            baseName = "STIXTwoMath-Regular" as CFString
        case .upright:
            baseName = "Georgia" as CFString
        }
        let font = CTFontCreateWithName(baseName, clamped, nil)
        return font
    }

    private static func makeLine(_ text: String, size: CGFloat, style: MathStyle, color: CGColor) -> (CTLine, BoxMetrics) {
        let font = makeFont(size: size, style: style)
        let attrs: [NSAttributedString.Key: Any] = [
            .font: font,
            .foregroundColor: color
        ]
        let attrStr = NSAttributedString(string: text, attributes: attrs)
        let line = CTLineCreateWithAttributedString(attrStr)
        var asc: CGFloat = 0
        var desc: CGFloat = 0
        var lead: CGFloat = 0
        let w = CGFloat(CTLineGetTypographicBounds(line, &asc, &desc, &lead))
        return (line, BoxMetrics(width: max(0, w), ascent: asc, descent: desc))
    }

    private static func isAboveBelowBigOp(_ node: MathNode, display: Bool) -> Bool {
        if case .text(_, _, _, let limitsAboveBelow, _) = node.kind {
            return display && limitsAboveBelow
        }
        return false
    }

    private static func measure(_ node: MathNode, fontSize: CGFloat, display: Bool, color: CGColor) -> BoxMetrics {
        switch node.kind {
        case .row(let children):
            var totalW: CGFloat = 0
            var maxAsc: CGFloat = fontSize * 0.72
            var maxDesc: CGFloat = fontSize * 0.22
            for (i, ch) in children.enumerated() {
                let m = measure(ch, fontSize: fontSize, display: display, color: color)
                var padL: CGFloat = 0
                var padR: CGFloat = 0
                if case .text(_, _, _, _, let isBin) = ch.kind, isBin {
                    let isUnary = (i == 0) || isPrecedingOperator(children[i - 1])
                    if !isUnary {
                        padL = fontSize * 0.20
                        padR = fontSize * 0.20
                    } else {
                        padR = fontSize * 0.06
                    }
                }
                totalW += padL + m.width + padR
                maxAsc = max(maxAsc, m.ascent)
                maxDesc = max(maxDesc, m.descent)
            }
            return BoxMetrics(width: totalW, ascent: maxAsc, descent: maxDesc)

        case .text(let s, let style, let isBigOp, _, _):
            let sz = isBigOp ? fontSize * (display ? 1.72 : 1.28) : fontSize
            let (_, m) = makeLine(s, size: sz, style: style, color: color)
            if isBigOp {
                let mid = (m.ascent + m.descent) * 0.5
                let axis = fontSize * 0.26
                return BoxMetrics(width: m.width + fontSize * 0.08, ascent: mid + axis, descent: max(0, mid - axis))
            }
            return m

        case .space(let em):
            return BoxMetrics(width: max(0, em * fontSize), ascent: 0, descent: 0)

        case .frac(let num, let den):
            let childSz = fontSize * (display ? 0.88 : 0.74)
            let nm = measure(num, fontSize: childSz, display: false, color: color)
            let dm = measure(den, fontSize: childSz, display: false, color: color)
            let axis = fontSize * 0.28
            let gap = max(2.2, fontSize * 0.14)
            let barH = max(1.0, fontSize * 0.065)
            let padX = fontSize * 0.16
            let w = max(nm.width, dm.width) + padX * 2
            let asc = axis + barH * 0.5 + gap + nm.height
            let desc = max(0, (barH * 0.5 + gap + dm.height) - axis)
            return BoxMetrics(width: w, ascent: asc, descent: desc)

        case .sqrt(let rad, let idx):
            let rm = measure(rad, fontSize: fontSize, display: display, color: color)
            let hookW = fontSize * 0.62
            let topPad = max(2.5, fontSize * 0.18)
            let rightPad = fontSize * 0.12
            var idxW: CGFloat = 0
            if let idx {
                let im = measure(idx, fontSize: fontSize * 0.60, display: false, color: color)
                idxW = max(0, im.width - hookW * 0.35)
            }
            return BoxMetrics(
                width: idxW + hookW + rm.width + rightPad,
                ascent: rm.ascent + topPad,
                descent: max(rm.descent, fontSize * 0.18)
            )

        case .script(let base, let sup, let sub):
            let bm = measure(base, fontSize: fontSize, display: display, color: color)
            let scriptSz = fontSize * 0.68
            if isAboveBelowBigOp(base, display: display) {
                let sm = sup.map { measure($0, fontSize: scriptSz, display: false, color: color) }
                let bmSub = sub.map { measure($0, fontSize: scriptSz, display: false, color: color) }
                let gap = fontSize * 0.10
                let w = max(bm.width, max(sm?.width ?? 0, bmSub?.width ?? 0)) + fontSize * 0.12
                let asc = bm.ascent + (sm.map { gap + $0.height } ?? 0)
                let desc = bm.descent + (bmSub.map { gap + $0.height } ?? 0)
                return BoxMetrics(width: w, ascent: asc, descent: desc)
            }
            let sm = sup.map { measure($0, fontSize: scriptSz, display: false, color: color) }
            let subM = sub.map { measure($0, fontSize: scriptSz, display: false, color: color) }
            let supShift = max(bm.ascent * 0.55, fontSize * 0.40)
            let subShift = max(bm.descent * 0.60, fontSize * 0.24)
            let scriptW = max(sm?.width ?? 0, subM?.width ?? 0)
            let gap = fontSize * 0.04
            let asc = max(bm.ascent, (sm.map { supShift + $0.ascent } ?? 0))
            let desc = max(bm.descent, (subM.map { subShift + $0.descent } ?? 0))
            return BoxMetrics(width: bm.width + gap + scriptW, ascent: asc, descent: desc)

        case .delim(let left, let body, let right):
            let bm = measure(body, fontSize: fontSize, display: display, color: color)
            let delSz = max(fontSize, bm.height * 0.92)
            let lw = left.isEmpty ? 0 : makeLine(left, size: delSz, style: .upright, color: color).1.width + fontSize * 0.06
            let rw = right.isEmpty ? 0 : makeLine(right, size: delSz, style: .upright, color: color).1.width + fontSize * 0.06
            return BoxMetrics(width: lw + bm.width + rw, ascent: max(bm.ascent, delSz * 0.65), descent: max(bm.descent, delSz * 0.25))

        case .accent(_, let body):
            let bm = measure(body, fontSize: fontSize, display: display, color: color)
            return BoxMetrics(width: bm.width, ascent: bm.ascent + fontSize * 0.26, descent: bm.descent)
        }
    }

    private static func isPrecedingOperator(_ node: MathNode) -> Bool {
        if case .text(_, _, _, _, let isBin) = node.kind { return isBin }
        return false
    }

    /// Draws `node` with origin `(x, baselineY)` in a top-left-origin (y downward) CGContext.
    private static func draw(
        _ node: MathNode,
        at x: CGFloat,
        baselineY: CGFloat,
        fontSize: CGFloat,
        display: Bool,
        color: CGColor,
        into cg: CGContext
    ) {
        switch node.kind {
        case .row(let children):
            var curX = x
            for (i, ch) in children.enumerated() {
                let m = measure(ch, fontSize: fontSize, display: display, color: color)
                var padL: CGFloat = 0
                var padR: CGFloat = 0
                if case .text(_, _, _, _, let isBin) = ch.kind, isBin {
                    let isUnary = (i == 0) || isPrecedingOperator(children[i - 1])
                    if !isUnary {
                        padL = fontSize * 0.20
                        padR = fontSize * 0.20
                    } else {
                        padR = fontSize * 0.06
                    }
                }
                draw(ch, at: curX + padL, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)
                curX += padL + m.width + padR
            }

        case .text(let s, let style, let isBigOp, _, _):
            let sz = isBigOp ? fontSize * (display ? 1.72 : 1.28) : fontSize
            let (line, m) = makeLine(s, size: sz, style: style, color: color)
            var drawY = baselineY
            if isBigOp {
                let axis = fontSize * 0.26
                let visualCenter = (m.ascent - m.descent) * 0.5
                drawY = baselineY - axis + visualCenter
            }
            drawCTLine(line, at: CGPoint(x: x + (isBigOp ? fontSize * 0.04 : 0), y: drawY), into: cg)

        case .space:
            break

        case .frac(let num, let den):
            let childSz = fontSize * (display ? 0.88 : 0.74)
            let nm = measure(num, fontSize: childSz, display: false, color: color)
            let dm = measure(den, fontSize: childSz, display: false, color: color)
            let axis = fontSize * 0.28
            let gap = max(2.2, fontSize * 0.14)
            let barH = max(1.0, fontSize * 0.065)
            let padX = fontSize * 0.16
            let totalW = max(nm.width, dm.width) + padX * 2
            let barY = baselineY - axis

            // Draw vinculum bar
            cg.saveGState()
            cg.setFillColor(color)
            cg.fill(CGRect(x: x + padX * 0.35, y: barY - barH * 0.5, width: totalW - padX * 0.7, height: barH))
            cg.restoreGState()

            // Numerator centered above bar
            let numX = x + (totalW - nm.width) * 0.5
            let numBaseline = barY - barH * 0.5 - gap - nm.descent
            draw(num, at: numX, baselineY: numBaseline, fontSize: childSz, display: false, color: color, into: cg)

            // Denominator centered below bar
            let denX = x + (totalW - dm.width) * 0.5
            let denBaseline = barY + barH * 0.5 + gap + dm.ascent
            draw(den, at: denX, baselineY: denBaseline, fontSize: childSz, display: false, color: color, into: cg)

        case .sqrt(let rad, let idx):
            let rm = measure(rad, fontSize: fontSize, display: display, color: color)
            let hookW = fontSize * 0.62
            let topPad = max(2.5, fontSize * 0.18)
            let rightPad = fontSize * 0.12
            let strokeW = max(1.1, fontSize * 0.065)
            var idxW: CGFloat = 0
            if let idx {
                let im = measure(idx, fontSize: fontSize * 0.60, display: false, color: color)
                idxW = max(0, im.width - hookW * 0.35)
                let idxBaseY = baselineY - rm.ascent * 0.42
                draw(idx, at: x, baselineY: idxBaseY, fontSize: fontSize * 0.60, display: false, color: color, into: cg)
            }

            let topY = baselineY - rm.ascent - topPad * 0.65
            let botY = baselineY + max(rm.descent * 0.85, fontSize * 0.12)
            let midY = baselineY - rm.ascent * 0.25
            let rx = x + idxW

            // Crisp vector radical hook + top overbar
            cg.saveGState()
            cg.setStrokeColor(color)
            cg.setLineWidth(strokeW)
            cg.setLineCap(.round)
            cg.setLineJoin(.round)
            cg.move(to: CGPoint(x: rx + hookW * 0.08, y: midY + fontSize * 0.06))
            cg.addLine(to: CGPoint(x: rx + hookW * 0.28, y: midY))
            cg.addLine(to: CGPoint(x: rx + hookW * 0.52, y: botY))
            cg.addLine(to: CGPoint(x: rx + hookW * 0.94, y: topY))
            cg.addLine(to: CGPoint(x: rx + hookW + rm.width + rightPad * 0.7, y: topY))
            cg.strokePath()
            cg.restoreGState()

            draw(rad, at: rx + hookW, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)

        case .script(let base, let sup, let sub):
            let bm = measure(base, fontSize: fontSize, display: display, color: color)
            let scriptSz = fontSize * 0.68
            if isAboveBelowBigOp(base, display: display) {
                let sm = sup.map { measure($0, fontSize: scriptSz, display: false, color: color) }
                let subM = sub.map { measure($0, fontSize: scriptSz, display: false, color: color) }
                let gap = fontSize * 0.10
                let totalW = max(bm.width, max(sm?.width ?? 0, subM?.width ?? 0)) + fontSize * 0.12
                draw(base, at: x + (totalW - bm.width) * 0.5, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)
                if let sup, let sm {
                    let supBaseY = baselineY - bm.ascent - gap - sm.descent
                    draw(sup, at: x + (totalW - sm.width) * 0.5, baselineY: supBaseY, fontSize: scriptSz, display: false, color: color, into: cg)
                }
                if let sub, let subM {
                    let subBaseY = baselineY + bm.descent + gap + subM.ascent
                    draw(sub, at: x + (totalW - subM.width) * 0.5, baselineY: subBaseY, fontSize: scriptSz, display: false, color: color, into: cg)
                }
                return
            }
            draw(base, at: x, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)
            let sx = x + bm.width + fontSize * 0.04
            if let sup {
                let supShift = max(bm.ascent * 0.55, fontSize * 0.40)
                draw(sup, at: sx, baselineY: baselineY - supShift, fontSize: scriptSz, display: false, color: color, into: cg)
            }
            if let sub {
                let subShift = max(bm.descent * 0.60, fontSize * 0.24)
                draw(sub, at: sx, baselineY: baselineY + subShift, fontSize: scriptSz, display: false, color: color, into: cg)
            }

        case .delim(let left, let body, let right):
            let bm = measure(body, fontSize: fontSize, display: display, color: color)
            let delSz = max(fontSize, bm.height * 0.92)
            var curX = x
            if !left.isEmpty {
                let (line, lm) = makeLine(left, size: delSz, style: .upright, color: color)
                let midY = baselineY - (bm.ascent - bm.descent) * 0.5 + (lm.ascent - lm.descent) * 0.5
                drawCTLine(line, at: CGPoint(x: curX, y: midY), into: cg)
                curX += lm.width + fontSize * 0.06
            }
            draw(body, at: curX, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)
            curX += bm.width
            if !right.isEmpty {
                let (line, rm) = makeLine(right, size: delSz, style: .upright, color: color)
                let midY = baselineY - (bm.ascent - bm.descent) * 0.5 + (rm.ascent - rm.descent) * 0.5
                drawCTLine(line, at: CGPoint(x: curX + fontSize * 0.06, y: midY), into: cg)
            }

        case .accent(let kind, let body):
            let bm = measure(body, fontSize: fontSize, display: display, color: color)
            draw(body, at: x, baselineY: baselineY, fontSize: fontSize, display: display, color: color, into: cg)
            let yTop = baselineY - bm.ascent - fontSize * 0.12
            if kind == "bar" || kind == "overline" {
                cg.saveGState()
                cg.setStrokeColor(color)
                cg.setLineWidth(max(1.0, fontSize * 0.06))
                cg.move(to: CGPoint(x: x, y: yTop))
                cg.addLine(to: CGPoint(x: x + bm.width, y: yTop))
                cg.strokePath()
                cg.restoreGState()
            } else {
                let mark = (kind == "hat") ? "^" : (kind == "vec" ? "→" : "~")
                let (line, mm) = makeLine(mark, size: fontSize * 0.72, style: .upright, color: color)
                drawCTLine(line, at: CGPoint(x: x + (bm.width - mm.width) * 0.5, y: yTop + mm.ascent * 0.5), into: cg)
            }
        }
    }

    private static func drawCTLine(_ line: CTLine, at baselineOrigin: CGPoint, into cg: CGContext) {
        cg.saveGState()
        cg.translateBy(x: baselineOrigin.x, y: baselineOrigin.y)
        cg.scaleBy(x: 1.0, y: -1.0)
        cg.textMatrix = .identity
        cg.textPosition = .zero
        CTLineDraw(line, cg)
        cg.restoreGState()
    }

    // MARK: - Public 2x Retina PNG Entrypoint

    public struct RenderResult {
        public let pngData: Data
        public let displayWidth: Float
        public let displayHeight: Float
        public let baselinePx: Float
    }

    public static func render(latex: String, isDisplay: Bool, darkTheme: Bool) -> RenderResult? {
        let trimmed = latex.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }

        let fontSize: CGFloat = isDisplay ? 19.0 : 15.5
        let scale: CGFloat = 2.0
        let inkColor: CGColor = darkTheme
            ? CGColor(srgbRed: 0.94, green: 0.95, blue: 0.98, alpha: 1.0)
            : CGColor(srgbRed: 0.11, green: 0.12, blue: 0.15, alpha: 1.0)

        let ast = Parser(trimmed).parse()
        let metrics = measure(ast, fontSize: fontSize, display: isDisplay, color: inkColor)

        let padX: CGFloat = isDisplay ? 10.0 : 3.0
        let padY: CGFloat = isDisplay ? 6.0 : 2.0
        let logicalW = ceil(max(12.0, metrics.width + padX * 2))
        let logicalH = ceil(max(16.0, metrics.height + padY * 2))
        let pixW = Int(ceil(logicalW * scale))
        let pixH = Int(ceil(logicalH * scale))

        let colorSpace = CGColorSpaceCreateDeviceRGB()
        guard let cg = CGContext(
            data: nil,
            width: pixW,
            height: pixH,
            bitsPerComponent: 8,
            bytesPerRow: pixW * 4,
            space: colorSpace,
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ) else {
            return nil
        }

        cg.setAllowsAntialiasing(true)
        cg.setShouldAntialias(true)
        cg.setAllowsFontSmoothing(true)
        cg.setShouldSmoothFonts(true)

        // Flip to top-left origin and scale by 2x Retina
        cg.translateBy(x: 0, y: CGFloat(pixH))
        cg.scaleBy(x: scale, y: -scale)

        let baselineY = padY + metrics.ascent
        draw(ast, at: padX, baselineY: baselineY, fontSize: fontSize, display: isDisplay, color: inkColor, into: cg)

        guard let cgImage = cg.makeImage() else { return nil }
        let mutableData = NSMutableData()
        guard let dest = CGImageDestinationCreateWithData(mutableData, UTType.png.identifier as CFString, 1, nil) else {
            return nil
        }
        CGImageDestinationAddImage(dest, cgImage, nil)
        guard CGImageDestinationFinalize(dest) else { return nil }

        // CSS vertical-align offset: negative lowers the image bottom below the text baseline
        let baselinePx: Float = isDisplay ? 0.0 : -Float(metrics.descent + padY)
        return RenderResult(
            pngData: mutableData as Data,
            displayWidth: Float(logicalW),
            displayHeight: Float(logicalH),
            baselinePx: baselinePx
        )
    }
}
