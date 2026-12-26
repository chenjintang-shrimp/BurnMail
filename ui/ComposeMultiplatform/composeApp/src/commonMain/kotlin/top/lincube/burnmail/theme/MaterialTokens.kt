package top.lincube.burnmail.theme

import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.SpringSpec
import androidx.compose.animation.core.TweenSpec
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.material3.Typography
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import top.lincube.burnmail.core.MaterialDesignStyle

val LocalMaterialDesignStyle = compositionLocalOf { MaterialDesignStyle.M3Expressive }
val LocalIsDarkTheme = compositionLocalOf { false }

/**
 * Official Google Material 3 Expressive spring physics tokens (m3.material.io/styles/motion)
 * and Material Design 2 standard duration-and-easing specs (m2.material.io/design/motion).
 */
object MaterialMotion {
    // M3 Expressive Spatial springs (bouncy overshoot for position, size, scale, shape morphs)
    fun <T> expressiveFastSpatial(): SpringSpec<T> = spring(dampingRatio = 0.6f, stiffness = 800f)
    fun <T> expressiveDefaultSpatial(): SpringSpec<T> = spring(dampingRatio = 0.8f, stiffness = 380f)
    fun <T> expressiveSlowSpatial(): SpringSpec<T> = spring(dampingRatio = 0.8f, stiffness = 200f)

    // M3 Expressive Effects springs (damping = 1.0, zero overshoot for color/opacity/elevation)
    fun <T> expressiveFastEffects(): SpringSpec<T> = spring(dampingRatio = 1.0f, stiffness = 3800f)
    fun <T> expressiveDefaultEffects(): SpringSpec<T> = spring(dampingRatio = 1.0f, stiffness = 1600f)
    fun <T> expressiveSlowEffects(): SpringSpec<T> = spring(dampingRatio = 1.0f, stiffness = 800f)

    // M2 Classic standard easing (FastOutSlowIn, 200–300ms, no bounce)
    fun <T> m2Standard(durationMs: Int = 220): TweenSpec<T> =
        tween(durationMillis = durationMs, easing = FastOutSlowInEasing)
}

/**
 * Official Google Material Design 2 Dark Theme elevation overlay formula:
 * Base #121212 with semi-transparent white overlay matching exact dp elevation table:
 * 0dp=0%, 1dp=5%, 2dp=7%, 3dp=8%, 4dp=9%, 6dp=11%, 8dp=12%, 12dp=14%, 16dp=15%, 24dp=16%.
 */
fun m2DarkSurfaceColor(elevation: Dp): Color {
    val base = Color(0xFF121212)
    val alpha = when {
        elevation <= 0.dp -> 0.00f
        elevation <= 1.dp -> 0.05f
        elevation <= 2.dp -> 0.07f
        elevation <= 3.dp -> 0.08f
        elevation <= 4.dp -> 0.09f
        elevation <= 6.dp -> 0.11f
        elevation <= 8.dp -> 0.12f
        elevation <= 12.dp -> 0.14f
        elevation <= 16.dp -> 0.15f
        else -> 0.16f
    }
    return if (alpha <= 0f) base else Color.White.copy(alpha = alpha).compositeOver(base)
}

/**
 * Typography scales tuned to Google's M2 (Roboto Medium/Regular, wide letter-spaced uppercase labels)
 * vs M3 Expressive (bold emphasized display/headlines, tighter optical tracking, high contrast).
 */
fun burnMailTypography(style: MaterialDesignStyle): Typography = when (style) {
    MaterialDesignStyle.M2Classic -> Typography(
        headlineSmall = TextStyle(fontSize = 22.sp, lineHeight = 28.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.sp),
        titleLarge = TextStyle(fontSize = 20.sp, lineHeight = 26.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.15.sp),
        titleMedium = TextStyle(fontSize = 16.sp, lineHeight = 22.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.15.sp),
        titleSmall = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.1.sp),
        bodyLarge = TextStyle(fontSize = 15.sp, lineHeight = 22.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.25.sp),
        bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.25.sp),
        bodySmall = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.4.sp),
        labelLarge = TextStyle(fontSize = 13.5.sp, lineHeight = 18.sp, fontWeight = FontWeight.Medium, letterSpacing = 1.15.sp),
        labelMedium = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.5.sp),
        labelSmall = TextStyle(fontSize = 11.sp, lineHeight = 14.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.4.sp)
    )
    MaterialDesignStyle.M3Expressive -> Typography(
        headlineSmall = TextStyle(fontSize = 26.sp, lineHeight = 32.sp, fontWeight = FontWeight.Bold, letterSpacing = (-0.4).sp),
        titleLarge = TextStyle(fontSize = 22.sp, lineHeight = 28.sp, fontWeight = FontWeight.Bold, letterSpacing = (-0.3).sp),
        titleMedium = TextStyle(fontSize = 17.sp, lineHeight = 23.sp, fontWeight = FontWeight.Bold, letterSpacing = (-0.15).sp),
        titleSmall = TextStyle(fontSize = 14.5.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold, letterSpacing = 0.sp),
        bodyLarge = TextStyle(fontSize = 15.5.sp, lineHeight = 23.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.1.sp),
        bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.15.sp),
        bodySmall = TextStyle(fontSize = 12.5.sp, lineHeight = 17.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.2.sp),
        labelLarge = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Bold, letterSpacing = 0.1.sp),
        labelMedium = TextStyle(fontSize = 12.5.sp, lineHeight = 16.sp, fontWeight = FontWeight.SemiBold, letterSpacing = 0.25.sp),
        labelSmall = TextStyle(fontSize = 11.5.sp, lineHeight = 15.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.3.sp)
    )
    MaterialDesignStyle.M3Baseline -> Typography(
        headlineSmall = TextStyle(fontSize = 24.sp, lineHeight = 30.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.sp),
        titleLarge = TextStyle(fontSize = 21.sp, lineHeight = 27.sp, fontWeight = FontWeight.SemiBold, letterSpacing = 0.sp),
        titleMedium = TextStyle(fontSize = 16.sp, lineHeight = 22.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.15.sp),
        titleSmall = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.1.sp),
        bodyLarge = TextStyle(fontSize = 15.sp, lineHeight = 22.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.25.sp),
        bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.25.sp),
        bodySmall = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Normal, letterSpacing = 0.4.sp),
        labelLarge = TextStyle(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.1.sp),
        labelMedium = TextStyle(fontSize = 12.sp, lineHeight = 16.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.5.sp),
        labelSmall = TextStyle(fontSize = 11.sp, lineHeight = 14.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.5.sp)
    )
}
