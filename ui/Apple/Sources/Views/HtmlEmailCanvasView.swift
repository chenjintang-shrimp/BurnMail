import CBurnMailCore
import CoreGraphics
import CoreText
import Foundation
import ImageIO
import SwiftUI
#if os(macOS)
import AppKit
#elseif os(iOS)
import UIKit
#endif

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
    @Published var selectionRects: [CGRect] = []
    @Published var selectedText: String = ""

    var selectionStartDoc: CGPoint = .zero
    var selectionEndDoc: CGPoint = .zero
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
        self.selectionRects = []
        self.selectedText = ""
        self.revision += 1
    }

    func hitTestLink(at point: CGPoint) -> URL? {
        guard let doc else { return nil }
        guard let cUrl = bm_html_doc_hit_test_link(doc, Float(point.x), Float(point.y)) else { return nil }
        defer { bm_string_free(cUrl) }
        return URL(string: String(cString: cUrl))
    }

    private func applySelection(_ selPtr: UnsafeMutablePointer<bm_text_selection_t>?, updateEndpoints: Bool = true) {
        guard let selPtr else {
            clearSelection()
            return
        }
        defer { bm_text_selection_free(selPtr) }
        let sel = selPtr.pointee
        let txt = sel.selected_text.map { String(cString: $0) } ?? ""
        var rects: [CGRect] = []
        if let ptr = sel.rects, sel.rect_count > 0 {
            rects.reserveCapacity(sel.rect_count)
            for i in 0..<sel.rect_count {
                let r = ptr[i]
                rects.append(CGRect(x: CGFloat(r.x), y: CGFloat(r.y), width: CGFloat(r.width), height: CGFloat(r.height)))
            }
        }
        self.selectedText = txt
        self.selectionRects = rects
        if updateEndpoints, let first = rects.first, let last = rects.last {
            self.selectionStartDoc = CGPoint(x: first.minX, y: first.midY)
            self.selectionEndDoc = CGPoint(x: last.maxX, y: last.midY)
        }
    }

    func selectRange(anchor: CGPoint, focus: CGPoint, updateEndpoints: Bool = true) {
        guard let doc else { return }
        var outSel: UnsafeMutablePointer<bm_text_selection_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = bm_html_doc_select_range(doc, Float(anchor.x), Float(anchor.y), Float(focus.x), Float(focus.y), &outSel, &outErr)
        if let outErr { bm_error_free(outErr) }
        if st == BM_OK { applySelection(outSel, updateEndpoints: updateEndpoints) }
    }

    func selectWord(at point: CGPoint) {
        guard let doc else { return }
        var outSel: UnsafeMutablePointer<bm_text_selection_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = bm_html_doc_select_word(doc, Float(point.x), Float(point.y), &outSel, &outErr)
        if let outErr { bm_error_free(outErr) }
        if st == BM_OK { applySelection(outSel, updateEndpoints: true) }
    }

    func selectAll() {
        guard let doc else { return }
        var outSel: UnsafeMutablePointer<bm_text_selection_t>?
        var outErr: UnsafeMutablePointer<bm_error_t>?
        let st = bm_html_doc_select_all(doc, &outSel, &outErr)
        if let outErr { bm_error_free(outErr) }
        if st == BM_OK { applySelection(outSel, updateEndpoints: true) }
    }

    func clearSelection() {
        if !selectedText.isEmpty || !selectionRects.isEmpty {
            selectedText = ""
            selectionRects = []
        }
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

            ZStack(alignment: .topLeading) {
                Canvas(opaque: false, colorMode: .nonLinear, rendersAsynchronously: false) { context, _ in
                    context.withCGContext { cg in
                        draw(commands: engine.commands, into: cg)
                    }
                }
                .id(engine.revision)

                if !engine.selectionRects.isEmpty {
                    Canvas(opaque: false, colorMode: .nonLinear, rendersAsynchronously: false) { context, _ in
                        let fillCol = Color.accentColor.opacity(0.28)
                        for r in engine.selectionRects {
                            let path = Path(roundedRect: r, cornerRadius: 2.5)
                            context.fill(path, with: .color(fillCol))
                        }
                    }
                    .allowsHitTesting(false)
                }

                #if os(iOS)
                if !engine.selectedText.isEmpty, let firstR = engine.selectionRects.first, let lastR = engine.selectionRects.last {
                    // Start selection lollipop handle (draggable)
                    SelectionLollipopHandle(isStart: true, height: max(16, firstR.height))
                        .position(x: firstR.minX, y: firstR.midY)
                        .gesture(
                            DragGesture(minimumDistance: 0, coordinateSpace: .named("HtmlDocSpace"))
                                .onChanged { val in
                                    engine.selectionStartDoc = val.location
                                    engine.selectRange(anchor: val.location, focus: engine.selectionEndDoc, updateEndpoints: false)
                                }
                        )

                    // End selection lollipop handle (draggable)
                    SelectionLollipopHandle(isStart: false, height: max(16, lastR.height))
                        .position(x: lastR.maxX, y: lastR.midY)
                        .gesture(
                            DragGesture(minimumDistance: 0, coordinateSpace: .named("HtmlDocSpace"))
                                .onChanged { val in
                                    engine.selectionEndDoc = val.location
                                    engine.selectRange(anchor: engine.selectionStartDoc, focus: val.location, updateEndpoints: false)
                                }
                        )
                }
                #endif

                if !engine.selectedText.isEmpty, let firstR = engine.selectionRects.first, let lastR = engine.selectionRects.last {
                    let pillY = firstR.minY > 44 ? max(18, firstR.minY - 24) : (lastR.maxY + 26)
                    let pillX = min(max(104, firstR.midX), max(104, measuredWidth - 104))
                    selectionActionPill
                        .position(x: pillX, y: pillY)
                }
            }
            .coordinateSpace(name: "HtmlDocSpace")
            .frame(minWidth: 0, maxWidth: .infinity, minHeight: engine.contentSize.height, maxHeight: engine.contentSize.height, alignment: .topLeading)
            .contentShape(Rectangle())
            #if os(macOS)
            .gesture(
                DragGesture(minimumDistance: 3)
                    .onChanged { val in
                        engine.selectRange(anchor: val.startLocation, focus: val.location)
                    }
            )
            .highPriorityGesture(
                SpatialTapGesture(count: 2)
                    .onEnded { val in
                        engine.selectWord(at: val.location)
                    }
            )
            .simultaneousGesture(
                SpatialTapGesture(count: 1)
                    .onEnded { val in
                        if !engine.selectedText.isEmpty {
                            engine.clearSelection()
                        } else if let url = engine.hitTestLink(at: val.location) {
                            openURL(url)
                        }
                    }
            )
            .contextMenu {
                Button("Copy") { copySelectedText() }
                    .disabled(engine.selectedText.isEmpty)
                Button("Select All") { engine.selectAll() }
            }
            .background {
                if !engine.selectedText.isEmpty {
                    Button("") { copySelectedText() }
                        .keyboardShortcut("c", modifiers: .command)
                        .frame(width: 0, height: 0)
                        .opacity(0)
                }
            }
            #else
            .highPriorityGesture(
                SpatialTapGesture(count: 2)
                    .onEnded { val in
                        engine.selectWord(at: val.location)
                    }
            )
            .gesture(
                SpatialTapGesture(count: 1)
                    .onEnded { val in
                        if !engine.selectedText.isEmpty {
                            engine.clearSelection()
                        } else if let url = engine.hitTestLink(at: val.location) {
                            openURL(url)
                        }
                    }
            )
            .simultaneousGesture(
                LongPressGesture(minimumDuration: 0.35)
                    .sequenced(before: DragGesture(minimumDistance: 0))
                    .onChanged { value in
                        if case .second(true, let drag?) = value {
                            let dist = hypot(drag.location.x - drag.startLocation.x, drag.location.y - drag.startLocation.y)
                            if dist < 6 {
                                if engine.selectedText.isEmpty {
                                    engine.selectWord(at: drag.startLocation)
                                }
                            } else {
                                engine.selectRange(anchor: drag.startLocation, focus: drag.location)
                            }
                        }
                    }
            )
            #endif
        }
        .onChange(of: html) { _, _ in triggerRender() }
        .onChange(of: plainFallback) { _, _ in triggerRender() }
        .onChange(of: colorScheme) { _, _ in triggerRender() }
    }

    private var selectionActionPill: some View {
        HStack(spacing: 0) {
            Button("Copy") {
                copySelectedText()
                engine.clearSelection()
            }
            .buttonStyle(.plain)
            .font(.subheadline.weight(.medium))
            .padding(.horizontal, 12)
            .padding(.vertical, 7)

            Divider().frame(height: 16)

            Button("Select All") {
                engine.selectAll()
            }
            .buttonStyle(.plain)
            .font(.subheadline.weight(.medium))
            .padding(.horizontal, 12)
            .padding(.vertical, 7)

            Divider().frame(height: 16)

            Button {
                engine.clearSelection()
            } label: {
                Image(systemName: "xmark")
                    .font(.caption.weight(.semibold))
                    .padding(.horizontal, 10)
                    .padding(.vertical, 7)
            }
            .buttonStyle(.plain)
        }
        .background(.regularMaterial, in: Capsule())
        .overlay(Capsule().strokeBorder(Color.primary.opacity(0.12), lineWidth: 0.5))
        .shadow(color: .black.opacity(0.18), radius: 8, y: 3)
    }

    private func copySelectedText() {
        guard !engine.selectedText.isEmpty else { return }
        #if os(macOS)
        let pb = NSPasteboard.general
        pb.clearContents()
        pb.setString(engine.selectedText, forType: .string)
        #elseif os(iOS)
        UIPasteboard.general.string = engine.selectedText
        #endif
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

#if os(iOS)
private struct SelectionLollipopHandle: View {
    let isStart: Bool
    let height: CGFloat

    var body: some View {
        VStack(spacing: 0) {
            if isStart {
                Circle()
                    .fill(Color.accentColor)
                    .frame(width: 11, height: 11)
                Rectangle()
                    .fill(Color.accentColor)
                    .frame(width: 2, height: height)
            } else {
                Rectangle()
                    .fill(Color.accentColor)
                    .frame(width: 2, height: height)
                Circle()
                    .fill(Color.accentColor)
                    .frame(width: 11, height: 11)
            }
        }
        .frame(width: 30, height: height + 24)
        .contentShape(Rectangle())
    }
}
#endif
