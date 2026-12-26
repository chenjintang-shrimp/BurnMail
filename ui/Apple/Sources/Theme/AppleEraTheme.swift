import SwiftUI

// MARK: - Dual-Era Native Apple Design Modifiers (Liquid Glass vs iOS 18 / macOS Sonoma)

public struct EraGlassSurfaceModifier<S: InsettableShape>: ViewModifier {
    let era: AppleDesignEra
    let shape: S
    let tint: Color?
    let interactive: Bool
    let classicMaterial: Material
    let strokeOpacity: Double

    public init(
        era: AppleDesignEra,
        shape: S,
        tint: Color? = nil,
        interactive: Bool = false,
        classicMaterial: Material = .ultraThinMaterial,
        strokeOpacity: Double = 0.22
    ) {
        self.era = era
        self.shape = shape
        self.tint = tint
        self.interactive = interactive
        self.classicMaterial = classicMaterial
        self.strokeOpacity = strokeOpacity
    }

    @available(iOS 26.0, macOS 26.0, *)
    private func resolvedGlass() -> Glass {
        var g = Glass.regular
        if let tint { g = g.tint(tint) }
        if interactive { g = g.interactive() }
        return g
    }

    public func body(content: Content) -> some View {
        switch era {
        case .liquidGlass:
            if #available(iOS 26.0, macOS 26.0, *) {
                content
                    .glassEffect(resolvedGlass(), in: shape)
            } else {
                content
                    .background(classicMaterial, in: shape)
                    .overlay(
                        shape.strokeBorder(
                            LinearGradient(
                                colors: [Color.white.opacity(0.45), Color.white.opacity(0.08)],
                                startPoint: .topLeading,
                                endPoint: .bottomTrailing
                            ),
                            lineWidth: 1
                        )
                    )
                    .shadow(color: Color.black.opacity(0.14), radius: 14, y: 6)
            }
        case .classic18Sonoma:
            content
                .background {
                    if let tint {
                        shape.fill(tint)
                    } else {
                        shape.fill(classicMaterial)
                    }
                }
                .overlay(
                    shape.strokeBorder(Color.primary.opacity(strokeOpacity * 0.45), lineWidth: 0.5)
                )
        }
    }
}

public extension View {
    /// Applies true native `.glassEffect` in Liquid Glass era (iOS 26+ / macOS 26+)
    /// and classic Apple frosted material / hairline border in iOS 18 / macOS Sonoma era.
    func eraSurface<S: InsettableShape>(
        _ era: AppleDesignEra,
        in shape: S,
        tint: Color? = nil,
        interactive: Bool = false,
        classicMaterial: Material = .ultraThinMaterial
    ) -> some View {
        modifier(EraGlassSurfaceModifier(
            era: era,
            shape: shape,
            tint: tint,
            interactive: interactive,
            classicMaterial: classicMaterial
        ))
    }

    @ViewBuilder
    func eraProminentButton(_ era: AppleDesignEra, accent: Color) -> some View {
        switch era {
        case .liquidGlass:
            if #available(iOS 26.0, macOS 26.0, *) {
                self.buttonStyle(.glassProminent).tint(accent)
            } else {
                self.buttonStyle(.borderedProminent).tint(accent)
            }
        case .classic18Sonoma:
            self.buttonStyle(.borderedProminent).tint(accent)
        }
    }

    @ViewBuilder
    func eraSecondaryButton(_ era: AppleDesignEra) -> some View {
        switch era {
        case .liquidGlass:
            if #available(iOS 26.0, macOS 26.0, *) {
                self.buttonStyle(.glass)
            } else {
                self.buttonStyle(.bordered)
            }
        case .classic18Sonoma:
            self.buttonStyle(.bordered)
        }
    }

    @ViewBuilder
    func eraGlassId<ID: Hashable & Sendable>(_ id: ID, in namespace: Namespace.ID, era: AppleDesignEra) -> some View {
        if era == .liquidGlass {
            if #available(iOS 26.0, macOS 26.0, *) {
                self.glassEffectID(id, in: namespace)
            } else {
                self
            }
        } else {
            self
        }
    }
}

public extension ToolbarContent {
    /// Removes macOS 26/27 & iOS 26/27 Liquid Glass pill capsules around toolbar buttons
    /// when Classic iOS 18 / macOS Sonoma mode is active.
    @ToolbarContentBuilder
    func eraToolbarChrome(_ era: AppleDesignEra) -> some ToolbarContent {
        if #available(iOS 26.0, macOS 26.0, *) {
            self.sharedBackgroundVisibility(era == .classic18Sonoma ? .hidden : .automatic)
        } else {
            self
        }
    }
}

/// Authentic Classic iOS 18 / macOS Sonoma 10pt rounded-rectangle Search bar with
/// plain tinted Cancel button (avoids iOS 27 / macOS 27 Liquid Glass pill & circular X orb).
public struct Classic18SearchBar: View {
    @Binding public var text: String
    public let prompt: String
    public let accent: Color
    @FocusState private var isFocused: Bool

    public init(text: Binding<String>, prompt: String = "Search", accent: Color) {
        self._text = text
        self.prompt = prompt
        self.accent = accent
    }

    public var body: some View {
        HStack(spacing: 8) {
            HStack(spacing: 6) {
                Image(systemName: "magnifyingglass")
                    .font(.system(size: 14, weight: .medium))
                    .foregroundStyle(.secondary)

                TextField(prompt, text: $text)
                    .textFieldStyle(.plain)
                    .focused($isFocused)
                    #if !os(macOS)
                    .textInputAutocapitalization(.never)
                    #endif
                    .autocorrectionDisabled()

                if !text.isEmpty {
                    Button {
                        text = ""
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .font(.system(size: 14))
                            .foregroundStyle(.secondary)
                    }
                    .buttonStyle(.plain)
                }
            }
            .padding(.horizontal, 10)
            .padding(.vertical, 7)
            .background(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(searchFieldFill)
            )

            if isFocused || !text.isEmpty {
                Button("Cancel") {
                    text = ""
                    isFocused = false
                }
                .buttonStyle(.plain)
                .foregroundStyle(accent)
                .font(.subheadline)
                .transition(.move(edge: .trailing).combined(with: .opacity))
            }
        }
        .animation(.easeInOut(duration: 0.18), value: isFocused || !text.isEmpty)
    }

    private var searchFieldFill: Color {
        #if os(macOS)
        return Color.primary.opacity(0.08)
        #else
        return Color(uiColor: .tertiarySystemFill)
        #endif
    }
}

/// Authentic Classic iOS 18 / macOS Sonoma 9pt rounded-rectangle segmented control
/// (avoids iOS 27 / macOS 27 full-capsule Liquid Glass segmented pill).
public struct Classic18SegmentedControl<T: Hashable & Identifiable>: View {
    public let items: [T]
    @Binding public var selection: T
    public let title: (T) -> String
    @Namespace private var thumbNS
    @Environment(\.colorScheme) private var colorScheme

    public init(items: [T], selection: Binding<T>, title: @escaping (T) -> String) {
        self.items = items
        self._selection = selection
        self.title = title
    }

    public var body: some View {
        HStack(spacing: 2) {
            ForEach(items) { item in
                let isSelected = selection == item
                Button {
                    withAnimation(.spring(response: 0.24, dampingFraction: 0.86)) {
                        selection = item
                    }
                } label: {
                    Text(title(item))
                        .font(.system(size: 13, weight: isSelected ? .semibold : .medium))
                        .lineLimit(1)
                        .minimumScaleFactor(0.75)
                        .foregroundStyle(.primary)
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 6)
                        .background {
                            if isSelected {
                                RoundedRectangle(cornerRadius: 7, style: .continuous)
                                    .fill(thumbFill)
                                    .shadow(color: Color.black.opacity(colorScheme == .dark ? 0.35 : 0.12), radius: 2, y: 1)
                                    .matchedGeometryEffect(id: "classic-seg-thumb", in: thumbNS)
                            }
                        }
                }
                .buttonStyle(.plain)
            }
        }
        .padding(2)
        .background(
            RoundedRectangle(cornerRadius: 9, style: .continuous)
                .fill(trackFill)
        )
    }

    private var trackFill: Color {
        #if os(macOS)
        return Color.primary.opacity(0.08)
        #else
        return Color(uiColor: .tertiarySystemFill)
        #endif
    }

    private var thumbFill: Color {
        #if os(macOS)
        return colorScheme == .dark ? Color.white.opacity(0.18) : Color.white
        #else
        return colorScheme == .dark ? Color(uiColor: .secondarySystemGroupedBackground) : Color.white
        #endif
    }
}

public struct OptionalNativeSearchableModifier: ViewModifier {
    let enabled: Bool
    @Binding var text: String
    let prompt: String

    public init(enabled: Bool, text: Binding<String>, prompt: String) {
        self.enabled = enabled
        self._text = text
        self.prompt = prompt
    }

    public func body(content: Content) -> some View {
        if enabled {
            content.searchable(text: $text, prompt: prompt)
        } else {
            content
        }
    }
}

#if os(macOS)
import AppKit

/// Keeps macOS NavigationSplitView's native sidebar toggle in its original
/// sidebar-titlebar slot while stripping macOS 26/27 Liquid Glass bezel and
/// applying the active theme accent tint in Classic macOS Sonoma mode.
public struct MacToolbarEraPatcher: NSViewRepresentable {
    public let era: AppleDesignEra
    public let accent: Color

    public init(era: AppleDesignEra, accent: Color) {
        self.era = era
        self.accent = accent
    }

    public func makeNSView(context: Context) -> NSView {
        let v = NSView(frame: .zero)
        DispatchQueue.main.async { apply(to: v.window) }
        return v
    }

    public func updateNSView(_ nsView: NSView, context: Context) {
        DispatchQueue.main.async { apply(to: nsView.window) }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) { apply(to: nsView.window) }
    }

    private func apply(to window: NSWindow?) {
        guard let window, let toolbar = window.toolbar else { return }
        let isClassic = (era == .classic18Sonoma)
        let nsAccent = NSColor(accent)

        window.titlebarSeparatorStyle = isClassic ? .line : .automatic

        for item in toolbar.items {
            let idStr = item.itemIdentifier.rawValue.lowercased()
            let isSidebarToggle = (item.itemIdentifier == .toggleSidebar)
                || idStr.contains("sidebar")
                || (item.action == #selector(NSSplitViewController.toggleSidebar(_:)))

            if isSidebarToggle {
                item.isBordered = !isClassic
                if isClassic {
                    if let btn = item.view as? NSButton {
                        btn.isBordered = false
                        btn.contentTintColor = nsAccent
                    } else if let view = item.view {
                        patchButtons(in: view, isClassic: true, tint: nsAccent)
                    } else {
                        let img = NSImage(systemSymbolName: "sidebar.left", accessibilityDescription: "Toggle Sidebar")
                        let btn = NSButton(image: img ?? NSImage(), target: item.target, action: item.action)
                        btn.tag = 9018
                        btn.bezelStyle = .regularSquare
                        btn.isBordered = false
                        btn.contentTintColor = nsAccent
                        btn.toolTip = "Toggle Sidebar"
                        btn.frame = NSRect(x: 0, y: 0, width: 28, height: 24)
                        item.view = btn
                    }
                } else {
                    if let btn = item.view as? NSButton, btn.tag == 9018 {
                        item.view = nil
                        item.image = NSImage(systemSymbolName: "sidebar.left", accessibilityDescription: "Toggle Sidebar")
                    } else if let view = item.view {
                        patchButtons(in: view, isClassic: false, tint: nsAccent)
                    }
                    item.isBordered = true
                }
            } else if item.itemIdentifier != .flexibleSpace
                        && item.itemIdentifier != .space
                        && item.itemIdentifier != .sidebarTrackingSeparator {
                item.isBordered = !isClassic
                if let view = item.view {
                    patchButtons(in: view, isClassic: isClassic, tint: nsAccent)
                }
            }
        }
        toolbar.validateVisibleItems()
    }

    private func patchButtons(in view: NSView, isClassic: Bool, tint: NSColor) {
        for sub in view.subviews {
            if let btn = sub as? NSButton {
                btn.isBordered = !isClassic
                btn.contentTintColor = isClassic ? tint : nil
            }
            patchButtons(in: sub, isClassic: isClassic, tint: tint)
        }
    }
}
#endif

/// Wraps floating glass controls in Apple's native `GlassEffectContainer` when in Liquid Glass era,
/// or renders clean grouped layout in Classic iOS 18 / macOS Sonoma era.
public struct EraGlassCluster<Content: View>: View {
    let era: AppleDesignEra
    let spacing: CGFloat
    @ViewBuilder let content: () -> Content

    public init(era: AppleDesignEra, spacing: CGFloat = 10, @ViewBuilder content: @escaping () -> Content) {
        self.era = era
        self.spacing = spacing
        self.content = content
    }

    public var body: some View {
        if era == .liquidGlass {
            if #available(iOS 26.0, macOS 26.0, *) {
                GlassEffectContainer(spacing: spacing) {
                    content()
                }
            } else {
                content()
            }
        } else {
            content()
        }
    }
}

/// Subtle luminous backdrop so Liquid Glass floating bars optically refract warm/cool light,
/// while Classic iOS 18 / macOS Sonoma stays crisp system grouped surface.
public struct EraCanvasBackdrop: View {
    let era: AppleDesignEra
    let accent: Color
    @Environment(\.colorScheme) private var scheme

    public init(era: AppleDesignEra, accent: Color) {
        self.era = era
        self.accent = accent
    }

    public var body: some View {
        switch era {
        case .liquidGlass:
            ZStack {
                baseSurface
                RadialGradient(
                    colors: [
                        accent.opacity(scheme == .dark ? 0.16 : 0.10),
                        Color.clear
                    ],
                    center: .topTrailing,
                    startRadius: 20,
                    endRadius: 420
                )
                RadialGradient(
                    colors: [
                        Color.cyan.opacity(scheme == .dark ? 0.11 : 0.08),
                        Color.clear
                    ],
                    center: .bottomLeading,
                    startRadius: 20,
                    endRadius: 380
                )
            }
            .ignoresSafeArea()
        case .classic18Sonoma:
            baseSurface.ignoresSafeArea()
        }
    }

    private var baseSurface: Color {
        #if os(macOS)
        return Color(nsColor: .windowBackgroundColor)
        #else
        return Color(uiColor: era == .classic18Sonoma ? .systemGroupedBackground : .systemBackground)
        #endif
    }
}

public struct EraMetrics {
    public let era: AppleDesignEra

    public var cardRadius: CGFloat {
        era == .liquidGlass ? 24 : 12
    }

    public var pillRadius: CGFloat {
        era == .liquidGlass ? 999 : 10
    }

    public var rowCornerRadius: CGFloat {
        era == .liquidGlass ? 18 : 10
    }

    public var avatarSize: CGFloat {
        era == .liquidGlass ? 42 : 38
    }
}

/// Brand icon preview that renders either the Liquid Glass or Sonoma PNG asset cleanly
/// with Apple continuous squircle mask.
public struct EraAppIconBadge: View {
    let era: AppleDesignEra
    var size: CGFloat = 44

    public var body: some View {
        Image(era.iconAssetName)
            .resizable()
            .interpolation(.high)
            .scaledToFit()
            .frame(width: size, height: size)
            .clipShape(RoundedRectangle(cornerRadius: size * 0.225, style: .continuous))
            .overlay(
                RoundedRectangle(cornerRadius: size * 0.225, style: .continuous)
                    .strokeBorder(Color.white.opacity(era == .liquidGlass ? 0.42 : 0.18), lineWidth: era == .liquidGlass ? 1.0 : 0.5)
            )
            .shadow(color: Color.black.opacity(era == .liquidGlass ? 0.20 : 0.12), radius: era == .liquidGlass ? 10 : 5, y: 4)
    }
}
