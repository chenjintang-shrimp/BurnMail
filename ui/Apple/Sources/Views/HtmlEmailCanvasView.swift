import CBurnMailCore
import CoreGraphics
import CoreText
import Foundation
import ImageIO
import SwiftUI

// MARK: - Native Zero-WebView CoreGraphics / CoreText HTML Email Renderer

private struct CachedFontEntry {
    let ctFont: CTFont
    let ascent: CGFloat
    let descent: CGFloat
    let underline: Bool
    let strikethrough: Bool
}

private final class AppleHtmlHostContext {
    var nextFontId: UInt = 1
    var fonts: [UInt: CachedFontEntry] = [:]
    var images: [String: CGImage] = [:]
    var requestedRemoteUrls: Set<String> = []
    var loadRemoteImages: Bool
    var onRemoteImageLoaded: (() -> Void)?

    init(inlineImages: [String: Data], loadRemoteImages: Bool) {
        self.loadRemoteImages = loadRemoteImages
        for (cid, data) in inlineImages {
            if let cg = Self.decodeImage(data) {
                let clean = cid.trimmingCharacters(in: CharacterSet(charactersIn: "<>"))
                images[clean] = cg
                images["cid:\(clean)"] = cg
            }
        }
    }

    static func decodeImage(_ data: Data) -> CGImage? {
        guard let src = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(src, 0, nil)
    }

    func resolveImage(src: String) -> CGImage? {
        if let direct = images[src] { return direct }
        if src.lowercased().hasPrefix("cid:") {
            let key = String(src.dropFirst(4)).trimmingCharacters(in: CharacterSet(charactersIn: "<>"))
            if let found = images[key] ?? images["cid:\(key)"] { return found }
        }
        if src.lowercased().hasPrefix("data:image/"), let comma = src.firstIndex(of: ",") {
            let b64 = String(src[src.index(after: comma)...])
            if let data = Data(base64Encoded: b64, options: .ignoreUnknownCharacters), let cg = Self.decodeImage(data) {
                images[src] = cg
                return cg
            }
        }
        return nil
    }

    func createFont(desc: bm_font_desc_t) -> (UInt, bm_font_metrics_t) {
        let size = max(8.0, CGFloat(desc.size_px))
        let rawFamily = desc.family.map { String(cString: $0) } ?? ""
        let lower = rawFamily.lowercased()
        let isMono = lower.contains("mono") || lower.contains("courier") || lower.contains("consolas") || lower.contains("menlo")
        let isSerif = lower.contains("serif") && !lower.contains("sans") || lower.contains("georgia") || lower.contains("times")

        let baseFont: CTFont
        if isMono {
            baseFont = CTFontCreateUIFontForLanguage(.userFixedPitch, size, nil) ?? CTFontCreateWithName("Menlo" as CFString, size, nil)
        } else if isSerif {
            baseFont = CTFontCreateWithName("Georgia" as CFString, size, nil)
        } else {
            baseFont = CTFontCreateUIFontForLanguage(.system, size, nil) ?? CTFontCreateWithName("Helvetica Neue" as CFString, size, nil)
        }

        var traits: CTFontSymbolicTraits = []
        if desc.weight >= 600 { traits.insert(.traitBold) }
        if desc.italic { traits.insert(.traitItalic) }

        let finalFont: CTFont
        if !traits.isEmpty,
           let styled = CTFontCreateCopyWithSymbolicTraits(baseFont, size, nil, traits, traits) {
            finalFont = styled
        } else {
            finalFont = baseFont
        }

        let ascent = CTFontGetAscent(finalFont)
        let descent = CTFontGetDescent(finalFont)
        let leading = CTFontGetLeading(finalFont)
        let xHeight = CTFontGetXHeight(finalFont)

        let id = nextFontId
        nextFontId += 1
        fonts[id] = CachedFontEntry(
            ctFont: finalFont,
            ascent: ascent,
            descent: descent,
            underline: desc.underline,
            strikethrough: desc.linethrough
        )

        var metrics = bm_font_metrics_t()
        metrics.ascent = Float(ascent)
        metrics.descent = Float(descent)
        metrics.height = Float(max(size * 1.18, ascent + descent + max(0, leading)))
        metrics.x_height = Float(xHeight > 0 ? xHeight : size * 0.5)
        return (id, metrics)
    }

    func measureText(_ text: String, fontId: UInt) -> Float {
        guard !text.isEmpty else { return 0 }
        let ctFont = fonts[fontId]?.ctFont ?? CTFontCreateUIFontForLanguage(.system, 15, nil)!
        let attrs: [NSAttributedString.Key: Any] = [.font: ctFont]
        let attrStr = NSAttributedString(string: text, attributes: attrs)
        let line = CTLineCreateWithAttributedString(attrStr)
        let width = CTLineGetTypographicBounds(line, nil, nil, nil)
        return Float(ceil(width))
    }

    func scheduleRemoteImage(src: String) {
        guard loadRemoteImages else { return }
        let lower = src.lowercased()
        guard lower.hasPrefix("http://") || lower.hasPrefix("https://") else { return }
        guard !requestedRemoteUrls.contains(src) else { return }
        requestedRemoteUrls.insert(src)
        DispatchQueue.global(qos: .utility).async { [weak self] in
            guard let data = BurnMailCoreBridge.fetchRemoteUrl(src),
                  let cg = Self.decodeImage(data) else { return }
            DispatchQueue.main.async {
                guard let self else { return }
                self.images[src] = cg
                self.onRemoteImageLoaded?()
            }
        }
    }
}

private enum RenderCommand {
    case fillRect(CGRect, CGColor, CGFloat)
    case text(CGRect, String, UInt, CGColor)
    case border(CGRect, bm_borders_t)
    case image(CGRect, String)
    case listMarker(CGRect, bm_list_marker_type_t, CGColor)
    case pushClip(CGRect)
    case popClip
}

private final class NativeHtmlRenderEngine: ObservableObject {
    @Published var contentSize: CGSize = CGSize(width: 320, height: 120)
    @Published var commands: [RenderCommand] = []
    @Published var revision: Int = 0

    var hostContext: AppleHtmlHostContext?
    private var doc: OpaquePointer?
    private var lastHtml: String = ""
    private var lastDark: Bool = false
    private var lastWidth: CGFloat = 0

    deinit {
        if let doc { bm_html_doc_destroy(doc) }
    }

    func update(html: String, inlineImages: [String: Data], width: CGFloat, isDark: Bool, loadRemoteImages: Bool) {
        let clampedW = max(200, floor(width))
        let needsRecreate = (html != lastHtml) || (isDark != lastDark) || (doc == nil)

        if needsRecreate {
            if let old = doc {
                bm_html_doc_destroy(old)
                doc = nil
            }
            lastHtml = html
            lastDark = isDark

            let ctx = AppleHtmlHostContext(inlineImages: inlineImages, loadRemoteImages: loadRemoteImages)
            ctx.onRemoteImageLoaded = { [weak self] in
                guard let self else { return }
                self.relayout(width: self.lastWidth)
            }
            self.hostContext = ctx

            let styledHtml = Self.wrapEmailHtml(html, isDark: isDark)
            let unmanagedCtx = Unmanaged.passUnretained(ctx).toOpaque()

            var host = bm_html_host_t()
            host.struct_size = UInt32(MemoryLayout<bm_html_host_t>.size)
            host.default_font_size_px = 15.0
            host.dpi = 96.0
            host.user_data = unmanagedCtx

            host.create_font = { descPtr, outMetricsPtr, userData in
                guard let descPtr, let outMetricsPtr, let userData else { return 0 }
                let ctx = Unmanaged<AppleHtmlHostContext>.fromOpaque(userData).takeUnretainedValue()
                let (id, metrics) = ctx.createFont(desc: descPtr.pointee)
                outMetricsPtr.pointee = metrics
                return id
            }
            host.delete_font = { fontId, userData in
                guard let userData else { return }
                let ctx = Unmanaged<AppleHtmlHostContext>.fromOpaque(userData).takeUnretainedValue()
                ctx.fonts.removeValue(forKey: fontId)
            }
            host.measure_text = { textPtr, fontId, userData in
                guard let textPtr, let userData else { return 0 }
                let ctx = Unmanaged<AppleHtmlHostContext>.fromOpaque(userData).takeUnretainedValue()
                return ctx.measureText(String(cString: textPtr), fontId: fontId)
            }
            host.get_image_size = { srcPtr, _, outW, outH, userData in
                guard let srcPtr, let userData else { return }
                let ctx = Unmanaged<AppleHtmlHostContext>.fromOpaque(userData).takeUnretainedValue()
                let src = String(cString: srcPtr)
                if let img = ctx.resolveImage(src: src) {
                    // Math PNGs rendered at 2x (192 PPI) look sharp when scaled to logical CSS size
                    let scale: CGFloat = src.contains("math-") ? 2.0 : 1.0
                    outW?.pointee = Float(CGFloat(img.width) / scale)
                    outH?.pointee = Float(CGFloat(img.height) / scale)
                } else {
                    outW?.pointee = 0
                    outH?.pointee = 0
                }
            }
            host.load_image = { srcPtr, _, _, userData in
                guard let srcPtr, let userData else { return }
                let ctx = Unmanaged<AppleHtmlHostContext>.fromOpaque(userData).takeUnretainedValue()
                let src = String(cString: srcPtr)
                if ctx.resolveImage(src: src) == nil {
                    ctx.scheduleRemoteImage(src: src)
                }
            }

            var outDoc: OpaquePointer?
            var outErr: UnsafeMutablePointer<bm_error_t>?
            let status = styledHtml.withCString { cHtml in
                "SF Pro Text".withCString { cFont in
                    host.default_font_family = cFont
                    return bm_html_doc_create(cHtml, nil, &host, &outDoc, &outErr)
                }
            }
            if let outErr { bm_error_free(outErr) }
            if status == BM_OK {
                self.doc = outDoc
            }
            relayout(width: clampedW)
        } else if abs(clampedW - lastWidth) > 1.5 {
            relayout(width: clampedW)
        }
    }

    private func relayout(width: CGFloat) {
        lastWidth = width
        guard let doc else { return }
        var outW: Float = Float(width)
        var outH: Float = 100
        let lStatus = bm_html_doc_layout(doc, Float(width), &outW, &outH)
        guard lStatus == BM_OK else { return }

        var drawList: UnsafeMutablePointer<bm_draw_list_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let pStatus = bm_html_doc_paint(doc, 0, 0, nil, &drawList, &outErr)
        if let outErr { bm_error_free(outErr) }
        guard pStatus == BM_OK, let dl = drawList?.pointee else { return }
        defer { bm_draw_list_free(drawList) }

        var built: [RenderCommand] = []
        if let ptr = dl.commands, dl.count > 0 {
            built.reserveCapacity(dl.count)
            for i in 0..<dl.count {
                let cmd = ptr[i]
                let rect = CGRect(x: CGFloat(cmd.rect.x), y: CGFloat(cmd.rect.y), width: CGFloat(cmd.rect.width), height: CGFloat(cmd.rect.height))
                let color = CGColor(
                    srgbRed: CGFloat(cmd.color.r) / 255.0,
                    green: CGFloat(cmd.color.g) / 255.0,
                    blue: CGFloat(cmd.color.b) / 255.0,
                    alpha: CGFloat(cmd.color.a) / 255.0
                )
                switch cmd.kind {
                case BM_DRAW_FILL_RECT:
                    let rad = CGFloat(max(cmd.radius.top_left_x, cmd.radius.top_right_x))
                    built.append(.fillRect(rect, color, rad))
                case BM_DRAW_TEXT:
                    if let t = cmd.text {
                        built.append(.text(rect, String(cString: t), UInt(cmd.font_handle), color))
                    }
                case BM_DRAW_BORDER:
                    built.append(.border(rect, cmd.borders))
                case BM_DRAW_IMAGE:
                    if let s = cmd.src {
                        built.append(.image(rect, String(cString: s)))
                    }
                case BM_DRAW_LIST_MARKER:
                    built.append(.listMarker(rect, cmd.marker, color))
                case BM_DRAW_PUSH_CLIP:
                    built.append(.pushClip(rect))
                case BM_DRAW_POP_CLIP:
                    built.append(.popClip)
                default:
                    break
                }
            }
        }
        self.commands = built
        self.contentSize = CGSize(width: max(width, CGFloat(outW)), height: max(48, CGFloat(outH) + 20))
        self.revision += 1
    }

    func hitTestLink(at point: CGPoint) -> URL? {
        guard let doc else { return nil }
        guard let cUrl = bm_html_doc_hit_test_link(doc, Float(point.x), Float(point.y)) else { return nil }
        defer { bm_string_free(cUrl) }
        return URL(string: String(cString: cUrl))
    }

    private static func wrapEmailHtml(_ raw: String, isDark: Bool) -> String {
        let fg = isDark ? "#F2F2F7" : "#1C1C1E"
        let muted = isDark ? "#AEAEB2" : "#636366"
        let link = isDark ? "#64B5F6" : "#007AFF"
        let codeBg = isDark ? "rgba(255,255,255,0.09)" : "rgba(0,0,0,0.055)"
        let border = isDark ? "rgba(255,255,255,0.16)" : "rgba(0,0,0,0.12)"
        let baseCss = """
        <style>
        html, body { margin: 0; padding: 0; background: transparent; color: \(fg); font-family: -apple-system, sans-serif; font-size: 15px; line-height: 1.55; word-wrap: break-word; }
        a { color: \(link); text-decoration: none; }
        pre, code { font-family: Menlo, monospace; font-size: 13px; background: \(codeBg); border-radius: 8px; }
        pre { padding: 12px 14px; white-space: pre-wrap; word-break: break-word; border: 1px solid \(border); }
        code { padding: 2px 5px; word-break: break-word; }
        pre code { padding: 0; background: transparent; }
        blockquote { margin: 12px 0; padding: 8px 14px; border-left: 3px solid \(link); color: \(muted); background: \(codeBg); border-radius: 6px; }
        table { border-collapse: collapse; width: 100%; table-layout: fixed; margin: 12px 0; }
        th, td { border: 1px solid \(border); padding: 7px 10px; text-align: left; word-break: break-word; overflow-wrap: anywhere; }
        th { background: \(codeBg); font-weight: 600; }
        img { max-width: 100%; height: auto; }
        h1, h2, h3 { line-height: 1.28; margin-top: 16px; margin-bottom: 8px; }
        h1 { font-size: 21px; }
        h2 { font-size: 18px; }
        h3 { font-size: 16px; }
        </style>
        """
        if raw.lowercased().contains("<html") {
            return baseCss + raw
        }
        return "<!doctype html><html><head><meta charset=\"utf-8\">\(baseCss)</head><body>\(raw)</body></html>"
    }
}

public struct HtmlEmailCanvasView: View {
    public let html: String
    public let plainFallback: String
    public let inlineImages: [String: Data]
    public let loadRemoteImages: Bool

    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.openURL) private var openURL
    @StateObject private var engine = NativeHtmlRenderEngine()
    @State private var measuredWidth: CGFloat = 340

    public init(
        html: String,
        plainFallback: String,
        inlineImages: [String: Data] = [:],
        loadRemoteImages: Bool = true
    ) {
        self.html = html
        self.plainFallback = plainFallback
        self.inlineImages = inlineImages
        self.loadRemoteImages = loadRemoteImages
    }

    private var effectiveHtml: String {
        if !html.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            return html
        }
        let escaped = plainFallback
            .replacingOccurrences(of: "&", with: "&amp;")
            .replacingOccurrences(of: "<", with: "&lt;")
            .replacingOccurrences(of: ">", with: "&gt;")
            .replacingOccurrences(of: "\n", with: "<br/>")
        return "<p>\(escaped)</p>"
    }

    public var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            GeometryReader { geo in
                Color.clear
                    .onAppear {
                        measuredWidth = max(220, geo.size.width)
                        triggerRender()
                    }
                    .onChange(of: geo.size.width) { _, newW in
                        if abs(newW - measuredWidth) > 2 {
                            measuredWidth = max(220, newW)
                            triggerRender()
                        }
                    }
            }
            .frame(height: 0)

            Canvas(opaque: false, colorMode: .nonLinear, rendersAsynchronously: false) { context, _ in
                context.withCGContext { cg in
                    draw(commands: engine.commands, into: cg)
                }
            }
            .frame(minWidth: 0, maxWidth: .infinity, minHeight: engine.contentSize.height, maxHeight: engine.contentSize.height, alignment: .topLeading)
            .contentShape(Rectangle())
            .gesture(
                SpatialTapGesture()
                    .onEnded { value in
                        if let url = engine.hitTestLink(at: value.location) {
                            openURL(url)
                        }
                    }
            )
            .id(engine.revision)
        }
        .onChange(of: html) { _, _ in triggerRender() }
        .onChange(of: plainFallback) { _, _ in triggerRender() }
        .onChange(of: colorScheme) { _, _ in triggerRender() }
    }

    private func triggerRender() {
        engine.update(
            html: effectiveHtml,
            inlineImages: inlineImages,
            width: measuredWidth,
            isDark: colorScheme == .dark,
            loadRemoteImages: loadRemoteImages
        )
    }

    private func draw(commands: [RenderCommand], into cg: CGContext) {
        guard let hostCtx = engine.hostContext else { return }
        for cmd in commands {
            switch cmd {
            case .fillRect(let rect, let color, let radius):
                guard rect.width > 0 && rect.height > 0 && color.alpha > 0 else { continue }
                cg.saveGState()
                cg.setFillColor(color)
                if radius > 0.5 {
                    let r = min(radius, min(rect.width, rect.height) * 0.5)
                    let path = CGPath(roundedRect: rect, cornerWidth: r, cornerHeight: r, transform: nil)
                    cg.addPath(path)
                    cg.fillPath()
                } else {
                    cg.fill(rect)
                }
                cg.restoreGState()

            case .text(let rect, let text, let fontId, let color):
                guard !text.isEmpty else { continue }
                let entry = hostCtx.fonts[fontId]
                let ctFont = entry?.ctFont ?? CTFontCreateUIFontForLanguage(.system, 15, nil)!
                let ascent = entry?.ascent ?? CTFontGetAscent(ctFont)

                var attrs: [NSAttributedString.Key: Any] = [
                    .font: ctFont,
                    .foregroundColor: color
                ]
                if entry?.underline == true {
                    attrs[.underlineStyle] = NSUnderlineStyle.single.rawValue
                }
                if entry?.strikethrough == true {
                    attrs[.strikethroughStyle] = NSUnderlineStyle.single.rawValue
                }
                let attrStr = NSAttributedString(string: text, attributes: attrs)
                let line = CTLineCreateWithAttributedString(attrStr)

                // SwiftUI Canvas CGContext has top-left origin (y downward); CoreText draws upward from baseline.
                cg.saveGState()
                let baselineY = rect.minY + ascent
                cg.translateBy(x: rect.minX, y: baselineY)
                cg.scaleBy(x: 1.0, y: -1.0)
                cg.textMatrix = .identity
                cg.textPosition = .zero
                CTLineDraw(line, cg)
                cg.restoreGState()

            case .border(let rect, let borders):
                drawBorders(rect: rect, borders: borders, into: cg)

            case .image(let rect, let src):
                guard rect.width > 0 && rect.height > 0 else { continue }
                if let img = hostCtx.resolveImage(src: src) {
                    cg.saveGState()
                    cg.translateBy(x: rect.minX, y: rect.maxY)
                    cg.scaleBy(x: 1.0, y: -1.0)
                    cg.draw(img, in: CGRect(origin: .zero, size: rect.size))
                    cg.restoreGState()
                }

            case .listMarker(let rect, let marker, let color):
                cg.saveGState()
                let side = max(4, min(rect.width, rect.height) * 0.55)
                let box = CGRect(
                    x: rect.midX - side * 0.5,
                    y: rect.midY - side * 0.5,
                    width: side,
                    height: side
                )
                switch marker {
                case BM_MARKER_CIRCLE:
                    cg.setStrokeColor(color)
                    cg.setLineWidth(1.2)
                    cg.strokeEllipse(in: box)
                case BM_MARKER_SQUARE:
                    cg.setFillColor(color)
                    cg.fill(box)
                default:
                    cg.setFillColor(color)
                    cg.fillEllipse(in: box)
                }
                cg.restoreGState()

            case .pushClip(let rect):
                cg.saveGState()
                cg.clip(to: rect)

            case .popClip:
                cg.restoreGState()
            }
        }
    }

    private func drawBorders(rect: CGRect, borders: bm_borders_t, into cg: CGContext) {
        func sideColor(_ c: bm_color_t) -> CGColor {
            CGColor(
                srgbRed: CGFloat(c.r) / 255.0,
                green: CGFloat(c.g) / 255.0,
                blue: CGFloat(c.b) / 255.0,
                alpha: CGFloat(c.a) / 255.0
            )
        }
        func strokeSide(_ side: bm_border_side_t, from p1: CGPoint, to p2: CGPoint) {
            guard side.style != BM_BORDER_NONE, side.width > 0.1 else { return }
            cg.saveGState()
            cg.setStrokeColor(sideColor(side.color))
            cg.setLineWidth(CGFloat(side.width))
            if side.style == BM_BORDER_DASHED {
                cg.setLineDash(phase: 0, lengths: [4, 3])
            } else if side.style == BM_BORDER_DOTTED {
                cg.setLineDash(phase: 0, lengths: [1.5, 2.5])
            }
            cg.move(to: p1)
            cg.addLine(to: p2)
            cg.strokePath()
            cg.restoreGState()
        }

        // Uniform rounded border fast path
        if borders.radius.top_left_x > 0.5,
           borders.top.style != BM_BORDER_NONE,
           borders.top.width == borders.bottom.width,
           borders.top.width == borders.left.width {
            let r = min(CGFloat(borders.radius.top_left_x), min(rect.width, rect.height) * 0.5)
            cg.saveGState()
            cg.setStrokeColor(sideColor(borders.top.color))
            cg.setLineWidth(CGFloat(borders.top.width))
            cg.addPath(CGPath(roundedRect: rect.insetBy(dx: CGFloat(borders.top.width) * 0.5, dy: CGFloat(borders.top.width) * 0.5), cornerWidth: r, cornerHeight: r, transform: nil))
            cg.strokePath()
            cg.restoreGState()
            return
        }

        strokeSide(borders.top, from: CGPoint(x: rect.minX, y: rect.minY), to: CGPoint(x: rect.maxX, y: rect.minY))
        strokeSide(borders.right, from: CGPoint(x: rect.maxX, y: rect.minY), to: CGPoint(x: rect.maxX, y: rect.maxY))
        strokeSide(borders.bottom, from: CGPoint(x: rect.minX, y: rect.maxY), to: CGPoint(x: rect.maxX, y: rect.maxY))
        strokeSide(borders.left, from: CGPoint(x: rect.minX, y: rect.minY), to: CGPoint(x: rect.minX, y: rect.maxY))
    }
}
