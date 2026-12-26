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
