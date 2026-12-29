package top.lincube.burnmail.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import top.lincube.burnmail.core.BurnMailSettings
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.core.ThemeMode
import top.lincube.burnmail.core.platformDynamicColorScheme

data class AccentPreset(
    val name: String,
    val primaryLight: Color,
    val primaryContainerLight: Color,
    val onPrimaryContainerLight: Color,
    val tertiaryLight: Color,
    val tertiaryContainerLight: Color,
    val primaryDark: Color,
    val primaryContainerDark: Color,
    val onPrimaryContainerDark: Color,
    val tertiaryDark: Color,
    val tertiaryContainerDark: Color,
    // Expressive tinted surface tint seed
    val surfaceSeedLight: Color,
    val surfaceSeedDark: Color
)

/**
 * 6 curated M3 Expressive vibrant chromatic palettes (index 0 = BurnMail Amber from M3E Canvas spec)
 */
val kM3ExpressivePresets = listOf(
    AccentPreset(
        name = "BurnMail Amber",
        primaryLight = Color(0xFF8B5000),
        primaryContainerLight = Color(0xFFFFDCC2),
        onPrimaryContainerLight = Color(0xFF2C1600),
        tertiaryLight = Color(0xFF536443),
        tertiaryContainerLight = Color(0xFFD5EDC0),
        primaryDark = Color(0xFFFDB976),
        primaryContainerDark = Color(0xFF683C05),
        onPrimaryContainerDark = Color(0xFFFDDDC1),
        tertiaryDark = Color(0xFFB7D0A1),
        tertiaryContainerDark = Color(0xFF384D25),
        surfaceSeedLight = Color(0xFFFFF8F5),
        surfaceSeedDark = Color(0xFF17130F)
    ),
    AccentPreset(
        name = "Indigo Pulse",
        primaryLight = Color(0xFF3955D1),
        primaryContainerLight = Color(0xFFDBE2FF),
        onPrimaryContainerLight = Color(0xFF06165A),
        tertiaryLight = Color(0xFF8B4377),
        tertiaryContainerLight = Color(0xFFFFD8EE),
        primaryDark = Color(0xFFB4C5FF),
        primaryContainerDark = Color(0xFF1F389E),
        onPrimaryContainerDark = Color(0xFFDBE2FF),
        tertiaryDark = Color(0xFFFFACE3),
        tertiaryContainerDark = Color(0xFF6B2959),
        surfaceSeedLight = Color(0xFFF6F7FF),
        surfaceSeedDark = Color(0xFF10131C)
    ),
    AccentPreset(
        name = "Berry Pop",
        primaryLight = Color(0xFFB3266B),
        primaryContainerLight = Color(0xFFFFD8E6),
        onPrimaryContainerLight = Color(0xFF3E0021),
        tertiaryLight = Color(0xFF7E5200),
        tertiaryContainerLight = Color(0xFFFFDDB0),
        primaryDark = Color(0xFFFFB0CE),
        primaryContainerDark = Color(0xFF8A0E4E),
        onPrimaryContainerDark = Color(0xFFFFD8E6),
        tertiaryDark = Color(0xFFFFB951),
        tertiaryContainerDark = Color(0xFF5F3D00),
        surfaceSeedLight = Color(0xFFFFF7F9),
        surfaceSeedDark = Color(0xFF1A1115)
    ),
    AccentPreset(
        name = "Electric Teal",
        primaryLight = Color(0xFF006B66),
        primaryContainerLight = Color(0xFF7AF6EC),
        onPrimaryContainerLight = Color(0xFF00201E),
        tertiaryLight = Color(0xFF435E91),
        tertiaryContainerLight = Color(0xFFD7E2FF),
        primaryDark = Color(0xFF55DACF),
        primaryContainerDark = Color(0xFF00504C),
        onPrimaryContainerDark = Color(0xFF7AF6EC),
        tertiaryDark = Color(0xFFACC7FF),
        tertiaryContainerDark = Color(0xFF2A4678),
        surfaceSeedLight = Color(0xFFF3FBFA),
        surfaceSeedDark = Color(0xFF0E1616)
    ),
    AccentPreset(
        name = "Emerald Bloom",
        primaryLight = Color(0xFF0E6E3B),
        primaryContainerLight = Color(0xFF9DF7BA),
        onPrimaryContainerLight = Color(0xFF00210E),
        tertiaryLight = Color(0xFF336478),
        tertiaryContainerLight = Color(0xFFBBE9FF),
        primaryDark = Color(0xFF81DA9F),
        primaryContainerDark = Color(0xFF00522A),
        onPrimaryContainerDark = Color(0xFF9DF7BA),
        tertiaryDark = Color(0xFF9FD0E5),
        tertiaryContainerDark = Color(0xFF164C60),
        surfaceSeedLight = Color(0xFFF4FBF5),
        surfaceSeedDark = Color(0xFF0F1611)
    ),
    AccentPreset(
        name = "Violet Aura",
        primaryLight = Color(0xFF6B3FD1),
        primaryContainerLight = Color(0xFFE8DDFF),
        onPrimaryContainerLight = Color(0xFF22005D),
        tertiaryLight = Color(0xFF984062),
        tertiaryContainerLight = Color(0xFFFFD9E3),
        primaryDark = Color(0xFFCEBDFF),
        primaryContainerDark = Color(0xFF5124B4),
        onPrimaryContainerDark = Color(0xFFE8DDFF),
        tertiaryDark = Color(0xFFFFB0C9),
        tertiaryContainerDark = Color(0xFF7A284A),
        surfaceSeedLight = Color(0xFFF9F6FF),
        surfaceSeedDark = Color(0xFF14111C)
    )
)

/**
 * 6 authentic Material Design 2 brand palettes (Gmail Red, Google Blue, Google Reply Study Slate/Amber,
 * Android 10 Material Purple, Material Teal, Material Green) with desaturated 200-tone dark primaries.
 */
val kM2BrandPresets = listOf(
    AccentPreset(
        name = "Gmail Red",
        primaryLight = Color(0xFFD93025),
        primaryContainerLight = Color(0xFFFCE8E6),
        onPrimaryContainerLight = Color(0xFFA50E0E),
        tertiaryLight = Color(0xFF1A73E8),
        tertiaryContainerLight = Color(0xFFE8F0FE),
        primaryDark = Color(0xFFF28B82),
        primaryContainerDark = Color(0xFF442726),
        onPrimaryContainerDark = Color(0xFFFAD2CF),
        tertiaryDark = Color(0xFF8AB4F8),
        tertiaryContainerDark = Color(0xFF1E324F),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    ),
    AccentPreset(
        name = "Google Blue",
        primaryLight = Color(0xFF1A73E8),
        primaryContainerLight = Color(0xFFE8F0FE),
        onPrimaryContainerLight = Color(0xFF174EA6),
        tertiaryLight = Color(0xFF00897B),
        tertiaryContainerLight = Color(0xFFE0F2F1),
        primaryDark = Color(0xFF8AB4F8),
        primaryContainerDark = Color(0xFF1F314D),
        onPrimaryContainerDark = Color(0xFFD2E3FC),
        tertiaryDark = Color(0xFF80CBC4),
        tertiaryContainerDark = Color(0xFF1A3835),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    ),
    AccentPreset(
        name = "Reply Study",
        primaryLight = Color(0xFF344955),
        primaryContainerLight = Color(0xFFE3EAEF),
        onPrimaryContainerLight = Color(0xFF232F34),
        tertiaryLight = Color(0xFFF9AA33),
        tertiaryContainerLight = Color(0xFFFFF3E0),
        primaryDark = Color(0xFF90A4AE),
        primaryContainerDark = Color(0xFF28343B),
        onPrimaryContainerDark = Color(0xFFCFD8DC),
        tertiaryDark = Color(0xFFFFCC80),
        tertiaryContainerDark = Color(0xFF47361E),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    ),
    AccentPreset(
        name = "Material Purple",
        primaryLight = Color(0xFF6200EE),
        primaryContainerLight = Color(0xFFEDE7F6),
        onPrimaryContainerLight = Color(0xFF3700B3),
        tertiaryLight = Color(0xFF03DAC6),
        tertiaryContainerLight = Color(0xFFE0F7FA),
        primaryDark = Color(0xFFBB86FC),
        primaryContainerDark = Color(0xFF332645),
        onPrimaryContainerDark = Color(0xFFE8DEF8),
        tertiaryDark = Color(0xFF03DAC6),
        tertiaryContainerDark = Color(0xFF173A38),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    ),
    AccentPreset(
        name = "Material Teal",
        primaryLight = Color(0xFF00897B),
        primaryContainerLight = Color(0xFFE0F2F1),
        onPrimaryContainerLight = Color(0xFF004D40),
        tertiaryLight = Color(0xFF1E88E5),
        tertiaryContainerLight = Color(0xFFE3F2FD),
        primaryDark = Color(0xFF80CBC4),
        primaryContainerDark = Color(0xFF1C3836),
        onPrimaryContainerDark = Color(0xFFB2DFDB),
        tertiaryDark = Color(0xFF90CAF9),
        tertiaryContainerDark = Color(0xFF1E3247),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    ),
    AccentPreset(
        name = "Material Green",
        primaryLight = Color(0xFF1E8E3E),
        primaryContainerLight = Color(0xFFE6F4EA),
        onPrimaryContainerLight = Color(0xFF0D652D),
        tertiaryLight = Color(0xFF1A73E8),
        tertiaryContainerLight = Color(0xFFE8F0FE),
        primaryDark = Color(0xFF81C995),
        primaryContainerDark = Color(0xFF1E3826),
        onPrimaryContainerDark = Color(0xFFCEEAD6),
        tertiaryDark = Color(0xFF8AB4F8),
        tertiaryContainerDark = Color(0xFF1F314D),
        surfaceSeedLight = Color.White,
        surfaceSeedDark = Color(0xFF121212)
    )
)

fun presetsForStyle(style: MaterialDesignStyle): List<AccentPreset> =
    if (style == MaterialDesignStyle.M2Classic) kM2BrandPresets else kM3ExpressivePresets

private fun buildM2ColorScheme(dark: Boolean, accentIndex: Int): ColorScheme {
    val p = kM2BrandPresets[accentIndex.coerceIn(0, kM2BrandPresets.lastIndex)]
    return if (dark) {
        darkColorScheme(
            primary = p.primaryDark,
            onPrimary = Color(0xFF121212),
            primaryContainer = p.primaryContainerDark,
            onPrimaryContainer = p.onPrimaryContainerDark,
            secondary = p.primaryDark,
            secondaryContainer = p.primaryContainerDark,
            onSecondaryContainer = p.onPrimaryContainerDark,
            tertiary = p.tertiaryDark,
            tertiaryContainer = p.tertiaryContainerDark,
            background = Color(0xFF121212),
            surface = Color(0xFF121212),
            surfaceVariant = m2DarkSurfaceColor(3.dp),
            surfaceContainerLowest = Color(0xFF121212),
            surfaceContainerLow = m2DarkSurfaceColor(1.dp),
            surfaceContainer = m2DarkSurfaceColor(2.dp),
            surfaceContainerHigh = m2DarkSurfaceColor(4.dp),
            surfaceContainerHighest = m2DarkSurfaceColor(8.dp),
            outline = Color(0xFF5F6368),
            outlineVariant = Color(0xFF303134)
        )
    } else {
        lightColorScheme(
            primary = p.primaryLight,
            onPrimary = Color.White,
            primaryContainer = p.primaryContainerLight,
            onPrimaryContainer = p.onPrimaryContainerLight,
            secondary = p.primaryLight,
            secondaryContainer = p.primaryContainerLight,
            onSecondaryContainer = p.onPrimaryContainerLight,
            tertiary = p.tertiaryLight,
            tertiaryContainer = p.tertiaryContainerLight,
            background = Color.White,
            surface = Color.White,
            surfaceVariant = Color(0xFFF1F3F4),
            surfaceContainerLowest = Color.White,
            surfaceContainerLow = Color(0xFFFAFAFA),
            surfaceContainer = Color(0xFFF5F5F5),
            surfaceContainerHigh = Color(0xFFEEEEEE),
            surfaceContainerHighest = Color(0xFFE0E0E0),
            outline = Color(0xFFBDC1C6),
            outlineVariant = Color(0xFFE0E0E0)
        )
    }
}

private fun buildM3ColorScheme(dark: Boolean, expressive: Boolean, accentIndex: Int): ColorScheme {
    val idx = accentIndex.coerceIn(0, kM3ExpressivePresets.lastIndex)
    // Exact Material 3 Expressive Amber token table from M3E Canvas spec for index 0
    if (idx == 0) {
        return if (dark) {
            darkColorScheme(
                primary = Color(0xFFFDB976),
                onPrimary = Color(0xFF472A07),
                primaryContainer = Color(0xFF683C05),
                onPrimaryContainer = Color(0xFFFDDDC1),
                secondary = Color(0xFFDEC1A8),
                onSecondary = Color(0xFF3F2D19),
                secondaryContainer = Color(0xFF59422E),
                onSecondaryContainer = Color(0xFFFBDDC4),
                tertiary = Color(0xFFB7D0A1),
                onTertiary = Color(0xFF233515),
                tertiaryContainer = Color(0xFF384D25),
                onTertiaryContainer = Color(0xFFD2EABA),
                error = Color(0xFFF2B8B5),
                onError = Color(0xFF601410),
                errorContainer = Color(0xFF8C1D18),
                onErrorContainer = Color(0xFFF9DEDC),
                background = Color(0xFF17130F),
                onBackground = Color(0xFFE7E1DD),
                surface = Color(0xFF17130F),
                onSurface = Color(0xFFE7E1DD),
                surfaceVariant = Color(0xFF4F453D),
                onSurfaceVariant = Color(0xFFD1C4BA),
                surfaceContainerLowest = Color(0xFF120E0B),
                surfaceContainerLow = Color(0xFF1F1B18),
                surfaceContainer = Color(0xFF231F1C),
                surfaceContainerHigh = Color(0xFF2D2926),
                surfaceContainerHighest = Color(0xFF383431),
                outline = Color(0xFF9A8F85),
                outlineVariant = Color(0xFF4F453D),
                inverseSurface = Color(0xFFE7E1DD),
                inverseOnSurface = Color(0xFF34302C),
                inversePrimary = Color(0xFF8B5000)
            )
        } else {
            lightColorScheme(
                primary = Color(0xFF8B5000),
                onPrimary = Color(0xFFFFFFFF),
                primaryContainer = Color(0xFFFFDCC2),
                onPrimaryContainer = Color(0xFF2C1600),
                secondary = Color(0xFF725A44),
                onSecondary = Color(0xFFFFFFFF),
                secondaryContainer = Color(0xFFF6DFC8),
                onSecondaryContainer = Color(0xFF271905),
                tertiary = Color(0xFF536443),
                onTertiary = Color(0xFFFFFFFF),
                tertiaryContainer = Color(0xFFD5EDC0),
                onTertiaryContainer = Color(0xFF0E2004),
                error = Color(0xFFB3261E),
                onError = Color(0xFFFFFFFF),
                errorContainer = Color(0xFFF9DEDC),
                onErrorContainer = Color(0xFF410E0B),
                background = Color(0xFFFFF8F5),
                onBackground = Color(0xFF211A14),
                surface = Color(0xFFFFF8F5),
                onSurface = Color(0xFF211A14),
                surfaceVariant = Color(0xFFF2DFD1),
                onSurfaceVariant = Color(0xFF51443B),
                surfaceContainerLowest = Color(0xFFFFFFFF),
                surfaceContainerLow = Color(0xFFFCF1EA),
                surfaceContainer = Color(0xFFF7ECE4),
                surfaceContainerHigh = Color(0xFFF3E6DE),
                surfaceContainerHighest = Color(0xFFEDE0D8),
                outline = Color(0xFF83746A),
                outlineVariant = Color(0xFFD6C3B6),
                inverseSurface = Color(0xFF362F28),
                inverseOnSurface = Color(0xFFFBEEE5),
                inversePrimary = Color(0xFFFFB77C)
            )
        }
    }

    val p = kM3ExpressivePresets[idx]
    return if (dark) {
        darkColorScheme(
            primary = p.primaryDark,
            onPrimary = Color(0xFF0A1026),
            primaryContainer = p.primaryContainerDark,
            onPrimaryContainer = p.onPrimaryContainerDark,
            secondary = p.primaryDark.copy(alpha = 0.88f),
            secondaryContainer = p.primaryContainerDark.copy(alpha = if (expressive) 0.92f else 0.72f),
            onSecondaryContainer = p.onPrimaryContainerDark,
            tertiary = p.tertiaryDark,
            tertiaryContainer = p.tertiaryContainerDark,
            background = if (expressive) p.surfaceSeedDark else Color(0xFF111318),
            surface = if (expressive) p.surfaceSeedDark else Color(0xFF111318),
            surfaceVariant = Color(0xFF21242E),
            surfaceContainerLowest = Color(0xFF0C0E14),
            surfaceContainerLow = Color(0xFF161923),
            surfaceContainer = Color(0xFF1C202B),
            surfaceContainerHigh = Color(0xFF242937),
            surfaceContainerHighest = Color(0xFF2E3445)
        )
    } else {
        lightColorScheme(
            primary = p.primaryLight,
            onPrimary = Color.White,
            primaryContainer = p.primaryContainerLight,
            onPrimaryContainer = p.onPrimaryContainerLight,
            secondary = p.primaryLight.copy(alpha = 0.88f),
            secondaryContainer = p.primaryContainerLight.copy(alpha = if (expressive) 0.95f else 0.75f),
            onSecondaryContainer = p.onPrimaryContainerLight,
            tertiary = p.tertiaryLight,
            tertiaryContainer = p.tertiaryContainerLight,
            background = if (expressive) p.surfaceSeedLight else Color(0xFFF8F9FD),
            surface = if (expressive) p.surfaceSeedLight else Color(0xFFF8F9FD),
            surfaceVariant = Color(0xFFE6E8F2),
            surfaceContainerLowest = Color.White,
            surfaceContainerLow = Color(0xFFF2F4FC),
            surfaceContainer = Color(0xFFECEFF9),
            surfaceContainerHigh = Color(0xFFE4E8F5),
            surfaceContainerHighest = Color(0xFFDCE1F0)
        )
    }
}

private fun shapesForStyle(style: MaterialDesignStyle): Shapes = when (style) {
    MaterialDesignStyle.M2Classic -> Shapes(
        extraSmall = RoundedCornerShape(4.dp),
        small = RoundedCornerShape(4.dp),
        medium = RoundedCornerShape(4.dp),
        large = RoundedCornerShape(8.dp),
        extraLarge = RoundedCornerShape(8.dp)
    )
    MaterialDesignStyle.M3Expressive -> Shapes(
        extraSmall = RoundedCornerShape(8.dp),
        small = RoundedCornerShape(14.dp),
        medium = RoundedCornerShape(20.dp),
        large = RoundedCornerShape(28.dp),
        extraLarge = RoundedCornerShape(32.dp)
    )
    MaterialDesignStyle.M3Baseline -> Shapes(
        extraSmall = RoundedCornerShape(4.dp),
        small = RoundedCornerShape(8.dp),
        medium = RoundedCornerShape(12.dp),
        large = RoundedCornerShape(16.dp),
        extraLarge = RoundedCornerShape(28.dp)
    )
}

@Composable
fun BurnMailTheme(
    settings: BurnMailSettings,
    content: @Composable () -> Unit
) {
    val dark = when (settings.themeMode) {
        ThemeMode.System -> isSystemInDarkTheme()
        ThemeMode.Light -> false
        ThemeMode.Dark -> true
    }
    val style = settings.designStyle
    val dynamic = if (style != MaterialDesignStyle.M2Classic && settings.useDynamicColor) {
        platformDynamicColorScheme(dark)
    } else null

    val scheme = dynamic ?: when (style) {
        MaterialDesignStyle.M2Classic -> buildM2ColorScheme(dark, settings.accentIndex)
        MaterialDesignStyle.M3Expressive -> buildM3ColorScheme(dark, expressive = true, settings.accentIndex)
        MaterialDesignStyle.M3Baseline -> buildM3ColorScheme(dark, expressive = false, settings.accentIndex)
    }

    CompositionLocalProvider(
        LocalMaterialDesignStyle provides style,
        LocalIsDarkTheme provides dark
    ) {
        MaterialTheme(
            colorScheme = scheme,
            typography = burnMailTypography(style),
            shapes = shapesForStyle(style),
            content = content
        )
    }
}
