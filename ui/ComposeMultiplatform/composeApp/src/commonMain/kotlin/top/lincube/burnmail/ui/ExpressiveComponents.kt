package top.lincube.burnmail.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.*
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.Reply
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.theme.MaterialMotion
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/**
 * Official Google Material 3 Expressive Organic Scalloped Shapes (`MaterialShapes`):
 * - `lobes = 12, depth = 0.085f` -> Cookie12Sided / Sunny (signature scalloped M3E primary button!)
 * - `lobes = 9,  depth = 0.095f` -> Cookie9Sided (expressive action badge / selected avatar)
 * - `lobes = 4,  depth = 0.145f, rotationDeg = 45f` -> Clover4Leaf (organic 4-petal avatar/icon badge)
 */
class ScallopedCookieShape(
    private val lobes: Int = 12,
    private val depth: Float = 0.085f,
    private val rotationDeg: Float = 0f
) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline {
        val cx = size.width * 0.5f
        val cy = size.height * 0.5f
        val maxR = minOf(cx, cy)
        val baseR = maxR / (1f + depth)
        val rotRad = rotationDeg * PI / 180.0
        val steps = (lobes * 14).coerceAtLeast(72)
        val path = Path()
        for (i in 0..steps) {
            val theta = (2.0 * PI * i) / steps
            val r = baseR * (1.0 + depth * cos(lobes * theta))
            val angle = theta + rotRad
            val px = cx + (r * cos(angle)).toFloat()
            val py = cy + (r * sin(angle)).toFloat()
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        return Outline.Generic(path)
    }
}

/**
 * Signature Material 3 Expressive Scalloped Cookie Action Button (Cookie12Sided / Cookie9Sided):
 * Uses Canvas-drawn soft ambient glow + Box-clipped organic scalloped path (avoids Skia concave
 * Outline.Generic shadow clipping on Desktop/Skiko!) with spring bounce + playful twist on press.
 */
@Composable
fun ExpressiveCookieFab(
    icon: ImageVector,
    contentDescription: String,
    onClick: () -> Unit,
    lobes: Int = 12,
    size: Dp = 68.dp,
    containerColor: Color = MaterialTheme.colorScheme.primary,
    contentColor: Color = MaterialTheme.colorScheme.onPrimary,
    modifier: Modifier = Modifier
) {
    val interaction = remember { MutableInteractionSource() }
    val pressed by interaction.collectIsPressedAsState()
    val scale by animateFloatAsState(
        targetValue = if (pressed) 0.90f else 1f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eCookieScale"
    )
    val twist by animateFloatAsState(
        targetValue = if (pressed) 18f else 0f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eCookieTwist"
    )
    val depth = if (lobes >= 12) 0.085f else 0.095f
    val shape = remember(lobes, depth) { ScallopedCookieShape(lobes = lobes, depth = depth) }

    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .size(size + 12.dp)
            .scale(scale)
    ) {
        // Smooth radial ambient glow matching Android 16 M3 Expressive scalloped FABs
        Canvas(modifier = Modifier.fillMaxSize()) {
            val glowR = minOf(this.size.width, this.size.height) * 0.50f
            val glowCenter = center.copy(y = center.y + 2.dp.toPx())
            drawCircle(
                brush = androidx.compose.ui.graphics.Brush.radialGradient(
                    colorStops = arrayOf(
                        0.0f to containerColor.copy(alpha = if (pressed) 0.22f else 0.38f),
                        0.62f to containerColor.copy(alpha = if (pressed) 0.10f else 0.18f),
                        1.0f to Color.Transparent
                    ),
                    center = glowCenter,
                    radius = glowR
                ),
                radius = glowR,
                center = glowCenter
            )
        }

        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .size(size)
                .rotate(twist)
                .clip(shape)
                .background(containerColor)
                .clickable(
                    interactionSource = interaction,
                    indication = null,
                    onClick = onClick
                )
        ) {
            Icon(
                icon,
                contentDescription = contentDescription,
                tint = contentColor,
                modifier = Modifier
                    .size(if (size >= 64.dp) 28.dp else 23.dp)
                    .rotate(-twist)
            )
        }
    }
}

/**
 * Material 3 Expressive Contained Shape-Morphing Loading Indicator:
 * Morphs continuously between organic scalloped cookie / 4-lobe clover / 6-lobe flower / soft star
 * polygons inside a vibrant primaryContainer circle (per m3.material.io/components/loading-indicator).
 */
@Composable
fun ExpressiveLoadingIndicator(
    size: Dp = 36.dp,
    contained: Boolean = true,
    modifier: Modifier = Modifier
) {
    val transition = rememberInfiniteTransition(label = "m3eLoader")
    val phase by transition.animateFloat(
        initialValue = 0f,
        targetValue = 3f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 2700, easing = LinearEasing),
            repeatMode = RepeatMode.Restart
        ),
        label = "m3eMorphPhase"
    )
    val rotation by transition.animateFloat(
        initialValue = 0f,
        targetValue = 360f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 3600, easing = LinearEasing),
            repeatMode = RepeatMode.Restart
        ),
        label = "m3eLoaderRot"
    )

    val containerColor = MaterialTheme.colorScheme.primaryContainer
    val shapeColor = MaterialTheme.colorScheme.primary

    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .size(size)
            .then(if (contained) Modifier.clip(CircleShape).background(containerColor) else Modifier)
    ) {
        Canvas(modifier = Modifier.size(size * 0.68f).rotate(rotation)) {
            val cx = this.size.width * 0.5f
            val cy = this.size.height * 0.5f
            val baseR = this.size.minDimension * 0.39f

            // Morph smoothly between 3 iconic M3 Expressive organic lobe shapes:
            // 0 -> 4-lobe clover, 1 -> 6-lobe scalloped flower, 2 -> 8-lobe soft cookie
            fun radiusAt(theta: Double, p: Float): Float {
                val r4 = baseR * (1.0 + 0.22 * cos(4.0 * theta))
                val r6 = baseR * (1.0 + 0.16 * cos(6.0 * theta))
                val r8 = baseR * (1.0 + 0.12 * cos(8.0 * theta))
                return when {
                    p < 1f -> (r4 * (1f - p) + r6 * p).toFloat()
                    p < 2f -> {
                        val t = p - 1f
                        (r6 * (1f - t) + r8 * t).toFloat()
                    }
                    else -> {
                        val t = p - 2f
                        (r8 * (1f - t) + r4 * t).toFloat()
                    }
                }
            }

            val steps = 72
            val path = Path()
            for (i in 0..steps) {
                val theta = (2.0 * PI * i) / steps
                val r = radiusAt(theta, phase)
                val px = cx + r * cos(theta).toFloat()
                val py = cy + r * sin(theta).toFloat()
                if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            path.close()
            drawPath(path = path, color = shapeColor)
        }
    }
}

/**
 * Official Google Material 3 Expressive Wavy Linear Progress Indicator (m3.material.io):
 * - Smooth continuously flowing sinusoidal active wave ("wiggle") with rounded caps
 * - Amplitude eases flat at 0% and 100% per M3 Expressive motion spec
 * - Crisp 4dp gap between active wave and remaining straight track + trailing stop-indicator dot
 * - Pass `progress = null` for an indeterminate gliding wavy indicator!
 */
@Composable
fun ExpressiveWavyLinearProgressIndicator(
    progress: Float? = null,
    modifier: Modifier = Modifier,
    activeColor: Color = MaterialTheme.colorScheme.primary,
    trackColor: Color = MaterialTheme.colorScheme.secondaryContainer,
    wavelength: Dp = 28.dp,
    amplitude: Dp = 3.2.dp,
    strokeWidth: Dp = 4.dp
) {
    val transition = rememberInfiniteTransition(label = "m3eWavyProgress")
    val wavePhase by transition.animateFloat(
        initialValue = 0f,
        targetValue = (2.0 * PI).toFloat(),
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 1100, easing = LinearEasing),
            repeatMode = RepeatMode.Restart
        ),
        label = "m3eWavePhase"
    )
    val indetHead by transition.animateFloat(
        initialValue = 0f,
        targetValue = 1f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = 1500, easing = FastOutSlowInEasing),
            repeatMode = RepeatMode.Restart
        ),
        label = "m3eIndetHead"
    )

    val animatedProgress by animateFloatAsState(
        targetValue = (progress ?: 0.5f).coerceIn(0f, 1f),
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eWavyProgressVal"
    )

    Canvas(
        modifier = modifier
            .fillMaxWidth()
            .height(amplitude * 2 + strokeWidth + 4.dp)
    ) {
        val w = size.width
        val cy = size.height * 0.5f
        val strokePx = strokeWidth.toPx()
        val gapPx = 6.dp.toPx()
        val wlPx = wavelength.toPx().coerceAtLeast(12f)
        val maxAmpPx = amplitude.toPx()
        val halfStroke = strokePx * 0.5f

        val startX: Float
        val endX: Float
        val ampFactor: Float

        if (progress != null) {
            val p = animatedProgress.coerceIn(0f, 1f)
            startX = halfStroke
            endX = (halfStroke + (w - strokePx) * p).coerceIn(halfStroke, w - halfStroke)
            // Flatten amplitude gracefully near 0% and 100% per M3E spec
            ampFactor = when {
                p <= 0.02f -> 0f
                p >= 0.98f -> (1f - p) / 0.02f
                p < 0.08f -> (p - 0.02f) / 0.06f
                else -> 1f
            }.coerceIn(0f, 1f)
        } else {
            val span = w * 0.42f
            val center = -span * 0.5f + (w + span) * indetHead
            startX = (center - span * 0.5f).coerceIn(halfStroke, w - halfStroke)
            endX = (center + span * 0.5f).coerceIn(halfStroke, w - halfStroke)
            ampFactor = 1f
        }

        val ampPx = maxAmpPx * ampFactor

        // 1. Inactive track segment(s) with 4-6dp expressive gap
        if (progress != null) {
            val trackStart = (endX + gapPx).coerceAtLeast(halfStroke)
            val trackEnd = w - halfStroke
            if (trackEnd > trackStart + 1f) {
                drawLine(
                    color = trackColor,
                    start = Offset(trackStart, cy),
                    end = Offset(trackEnd, cy),
                    strokeWidth = strokePx,
                    cap = StrokeCap.Round
                )
            }
            // Iconic M3 Expressive trailing stop-indicator dot
            if (animatedProgress < 0.97f) {
                drawCircle(
                    color = activeColor,
                    radius = strokePx * 0.5f,
                    center = Offset(w - halfStroke, cy)
                )
            }
        } else {
            if (startX - gapPx > halfStroke + 1f) {
                drawLine(
                    color = trackColor,
                    start = Offset(halfStroke, cy),
                    end = Offset(startX - gapPx, cy),
                    strokeWidth = strokePx,
                    cap = StrokeCap.Round
                )
            }
            if (w - halfStroke > endX + gapPx + 1f) {
                drawLine(
                    color = trackColor,
                    start = Offset(endX + gapPx, cy),
                    end = Offset(w - halfStroke, cy),
                    strokeWidth = strokePx,
                    cap = StrokeCap.Round
                )
            }
        }

        // 2. Smooth flowing sinusoidal active wave ("wiggle")
        val segLen = endX - startX
        if (segLen > 1f) {
            val path = Path()
            val stepPx = 2.5f
            val steps = (segLen / stepPx).toInt().coerceAtLeast(2)
            for (i in 0..steps) {
                val t = i.toFloat() / steps.toFloat()
                val x = startX + segLen * t
                // Taper slightly at very ends so round caps stay visually centered on track axis
                val edgeTaper = if (segLen > wlPx * 0.5f) {
                    minOf(1f, minOf(x - startX, endX - x) / (wlPx * 0.25f))
                } else 1f
                val y = cy + sin((x / wlPx) * (2.0 * PI) - wavePhase).toFloat() * ampPx * edgeTaper
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            drawPath(
                path = path,
                color = activeColor,
                style = Stroke(
                    width = strokePx,
                    cap = StrokeCap.Round,
                    join = StrokeJoin.Round
                )
            )
        }
    }
}

/**
 * Material 3 Expressive Connected Button Group:
 * - Unselected segments have outer 24dp pill ends and crisp 6dp inner corners (2dp gap).
 * - Selected segment springs via Expressive Fast Spatial (damping 0.6, stiffness 800) into
 *   a full 24dp pill with vibrant secondaryContainer fill and bouncy scale feedback!
 */
@Composable
fun ExpressiveConnectedButtonGroup(
    options: List<String>,
    selectedIndex: Int,
    onSelect: (Int) -> Unit,
    modifier: Modifier = Modifier
) {
    Row(
        horizontalArrangement = Arrangement.spacedBy(3.dp),
        modifier = modifier
    ) {
        options.forEachIndexed { idx, label ->
            val selected = idx == selectedIndex
            val interaction = remember { MutableInteractionSource() }
            val pressed by interaction.collectIsPressedAsState()

            val targetStart = if (selected || idx == 0) 24.dp else 6.dp
            val targetEnd = if (selected || idx == options.lastIndex) 24.dp else 6.dp
            val startCorner by animateDpAsState(
                targetValue = if (pressed) 12.dp else targetStart,
                animationSpec = MaterialMotion.expressiveFastSpatial(),
                label = "m3eBtnStart$idx"
            )
            val endCorner by animateDpAsState(
                targetValue = if (pressed) 12.dp else targetEnd,
                animationSpec = MaterialMotion.expressiveFastSpatial(),
                label = "m3eBtnEnd$idx"
            )
            val scale by animateFloatAsState(
                targetValue = if (pressed) 0.94f else 1f,
                animationSpec = MaterialMotion.expressiveFastSpatial(),
                label = "m3eBtnScale$idx"
            )
            val bg by animateColorAsState(
                targetValue = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceContainerHigh,
                animationSpec = MaterialMotion.expressiveFastEffects(),
                label = "m3eBtnBg$idx"
            )
            val fg by animateColorAsState(
                targetValue = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant,
                animationSpec = MaterialMotion.expressiveFastEffects(),
                label = "m3eBtnFg$idx"
            )

            val shape = RoundedCornerShape(
                topStart = startCorner,
                bottomStart = startCorner,
                topEnd = endCorner,
                bottomEnd = endCorner
            )
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .weight(1f)
                    .height(38.dp)
                    .scale(scale)
                    .clip(shape)
                    .background(bg)
                    .clickable(interactionSource = interaction, indication = null) { onSelect(idx) }
                    .padding(horizontal = 10.dp)
            ) {
                Text(
                    label,
                    style = MaterialTheme.typography.labelLarge,
                    color = fg,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }
    }
}

/**
 * Material 3 Expressive Split Button (m3.material.io/components/split-button):
 * Primary pill action tightly paired (2dp gap) with a trailing menu trigger that spins 180°
 * and morphs its inner corner from 6dp -> 24dp via Expressive Fast Spatial spring when opened!
 */
@Composable
fun ExpressiveSplitButton(
    label: String,
    icon: ImageVector,
    onPrimaryClick: () -> Unit,
    menuItems: List<Pair<String, () -> Unit>>,
    modifier: Modifier = Modifier
) {
    var expanded by remember { mutableStateOf(false) }
    val chevronRot by animateFloatAsState(
        targetValue = if (expanded) 180f else 0f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eSplitRot"
    )
    val trailingInnerCorner by animateDpAsState(
        targetValue = if (expanded) 24.dp else 6.dp,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eSplitMorph"
    )

    Box(modifier = modifier) {
        Row(
            horizontalArrangement = Arrangement.spacedBy(2.dp),
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth()
        ) {
            Surface(
                onClick = onPrimaryClick,
                color = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
                shape = RoundedCornerShape(topStart = 24.dp, bottomStart = 24.dp, topEnd = 6.dp, bottomEnd = 6.dp),
                modifier = Modifier.weight(1f).height(48.dp)
            ) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.Center,
                    modifier = Modifier.padding(horizontal = 16.dp)
                ) {
                    Icon(icon, contentDescription = null, modifier = Modifier.size(19.dp))
                    Spacer(Modifier.width(8.dp))
                    Text(label, style = MaterialTheme.typography.labelLarge, maxLines = 1)
                }
            }

            Surface(
                onClick = { expanded = !expanded },
                color = MaterialTheme.colorScheme.primary,
                contentColor = MaterialTheme.colorScheme.onPrimary,
                shape = RoundedCornerShape(
                    topStart = trailingInnerCorner,
                    bottomStart = trailingInnerCorner,
                    topEnd = 24.dp,
                    bottomEnd = 24.dp
                ),
                modifier = Modifier.width(46.dp).height(48.dp)
            ) {
                Box(contentAlignment = Alignment.Center) {
                    Icon(
                        Icons.Default.KeyboardArrowDown,
                        contentDescription = "Compose format options",
                        modifier = Modifier.size(22.dp).rotate(chevronRot)
                    )
                }
            }
        }

        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
            shape = RoundedCornerShape(18.dp)
        ) {
            for ((title, action) in menuItems) {
                DropdownMenuItem(
                    text = { Text(title, fontWeight = FontWeight.Medium) },
                    onClick = {
                        expanded = false
                        action()
                    }
                )
            }
        }
    }
}

/**
 * Material 3 Expressive Floating Toolbar (m3.material.io/components/toolbars):
 * Pill-shaped elevated toolbar floating above the Reading Pane with circular icon buttons
 * (per Google guideline: avoid square icon buttons inside fully-rounded floating toolbars!).
 */
@Composable
fun ExpressiveFloatingToolbar(
    seen: Boolean,
    flagged: Boolean,
    onReply: () -> Unit,
    onToggleRead: () -> Unit,
    onToggleFlag: () -> Unit,
    onCompose: () -> Unit,
    modifier: Modifier = Modifier
) {
    Row(
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier
    ) {
        Surface(
            color = MaterialTheme.colorScheme.primaryContainer,
            contentColor = MaterialTheme.colorScheme.onPrimaryContainer,
            shadowElevation = 6.dp,
            shape = CircleShape
        ) {
            Row(
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.padding(horizontal = 10.dp, vertical = 6.dp)
            ) {
                ExpressiveRoundToolbarButton(
                    icon = Icons.AutoMirrored.Filled.Reply,
                    contentDescription = "Reply",
                    highlighted = false,
                    onClick = onReply
                )
                ExpressiveRoundToolbarButton(
                    icon = if (seen) Icons.Default.MarkEmailUnread else Icons.Default.MarkEmailRead,
                    contentDescription = if (seen) "Mark Unread" else "Mark Read",
                    highlighted = !seen,
                    onClick = onToggleRead
                )
                ExpressiveRoundToolbarButton(
                    icon = if (flagged) Icons.Default.Star else Icons.Default.StarOutline,
                    contentDescription = if (flagged) "Unflag" else "Flag",
                    highlighted = flagged,
                    activeTint = Color(0xFFE5A50A),
                    onClick = onToggleFlag
                )
            }
        }

        // Paired scalloped Cookie9Sided FAB beside the floating toolbar (classic M3 Expressive dock!)
        ExpressiveCookieFab(
            icon = Icons.Default.Edit,
            contentDescription = "New Mail",
            lobes = 9,
            size = 56.dp,
            onClick = onCompose
        )
    }
}

@Composable
private fun ExpressiveRoundToolbarButton(
    icon: ImageVector,
    contentDescription: String,
    highlighted: Boolean,
    activeTint: Color? = null,
    onClick: () -> Unit
) {
    val interaction = remember { MutableInteractionSource() }
    val pressed by interaction.collectIsPressedAsState()
    val scale by animateFloatAsState(
        targetValue = if (pressed) 0.86f else 1f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eToolScale"
    )
    val bg by animateColorAsState(
        targetValue = if (highlighted) MaterialTheme.colorScheme.primary.copy(alpha = 0.18f) else Color.Transparent,
        animationSpec = MaterialMotion.expressiveFastEffects(),
        label = "m3eToolBg"
    )
    Box(
        contentAlignment = Alignment.Center,
        modifier = Modifier
            .size(42.dp)
            .scale(scale)
            .clip(CircleShape)
            .background(bg)
            .clickable(interactionSource = interaction, indication = null, onClick = onClick)
    ) {
        Icon(
            icon,
            contentDescription = contentDescription,
            tint = if (highlighted && activeTint != null) activeTint else LocalContentColor.current,
            modifier = Modifier.size(21.dp)
        )
    }
}

/**
 * Spring-morphing Material 3 Expressive Organic Avatar:
 * Clover4Leaf (unselected) <-> Scalloped Cookie9Sided (selected) with spring rotation!
 */
@Composable
fun ExpressiveAvatar(
    initials: String,
    selected: Boolean,
    size: Dp = 44.dp,
    modifier: Modifier = Modifier
) {
    val rot by animateFloatAsState(
        targetValue = if (selected) 0f else 45f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eAvatarRot"
    )
    val scale by animateFloatAsState(
        targetValue = if (selected) 1.06f else 1f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "m3eAvatarScale"
    )
    val bg by animateColorAsState(
        targetValue = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.tertiaryContainer,
        animationSpec = MaterialMotion.expressiveFastEffects(),
        label = "m3eAvatarBg"
    )
    val fg by animateColorAsState(
        targetValue = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onTertiaryContainer,
        animationSpec = MaterialMotion.expressiveFastEffects(),
        label = "m3eAvatarFg"
    )
    val shape = remember(selected) {
        if (selected) ScallopedCookieShape(lobes = 9, depth = 0.09f, rotationDeg = 0f)
        else ScallopedCookieShape(lobes = 4, depth = 0.145f, rotationDeg = 0f)
    }
    Box(
        contentAlignment = Alignment.Center,
        modifier = modifier
            .size(size)
            .scale(scale)
            .rotate(rot)
            .clip(shape)
            .background(bg)
    ) {
        Text(
            initials,
            style = MaterialTheme.typography.titleMedium,
            color = fg,
            fontWeight = FontWeight.Bold,
            modifier = Modifier.rotate(-rot)
        )
    }
}

/**
 * Compact one-click Material Era Switcher pill (MD2 | MD3 | MD3E)
 */
@Composable
fun MaterialStyleSwitcherPill(
    current: MaterialDesignStyle,
    onSelect: (MaterialDesignStyle) -> Unit,
    modifier: Modifier = Modifier
) {
    val styles = listOf(
        MaterialDesignStyle.M2Classic,
        MaterialDesignStyle.M3Baseline,
        MaterialDesignStyle.M3Expressive
    )
    Surface(
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
        shape = CircleShape,
        modifier = modifier
    ) {
        Row(
            horizontalArrangement = Arrangement.spacedBy(2.dp),
            modifier = Modifier.padding(3.dp)
        ) {
            for (st in styles) {
                val active = st == current
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .clip(CircleShape)
                        .background(if (active) MaterialTheme.colorScheme.primary else Color.Transparent)
                        .clickable { onSelect(st) }
                        .padding(horizontal = 9.dp, vertical = 4.dp)
                ) {
                    Text(
                        st.shortLabel,
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = if (active) FontWeight.Bold else FontWeight.Medium,
                        color = if (active) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }
        }
    }
}
