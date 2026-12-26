package top.lincube.burnmail.ui

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.Undo
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import top.lincube.burnmail.core.MaterialDesignStyle
import top.lincube.burnmail.theme.LocalIsDarkTheme
import top.lincube.burnmail.theme.LocalMaterialDesignStyle
import top.lincube.burnmail.theme.MaterialMotion
import top.lincube.burnmail.theme.m2DarkSurfaceColor

enum class SnippetKind { Wrap, LinePrefix, Raw }

data class FormatSnippet(
    val label: String,
    val prefix: String,
    val suffix: String = "",
    val kind: SnippetKind = SnippetKind.Wrap,
    val accent: Boolean = false
)

val kTypstSnippets = listOf(
    FormatSnippet("#", "#", kind = SnippetKind.Raw, accent = true),
    FormatSnippet("$ $", "$ ", " $", kind = SnippetKind.Wrap, accent = true),
    FormatSnippet("$$", "\n$ ", " $\n", kind = SnippetKind.Wrap, accent = true),
    FormatSnippet("=", "= ", kind = SnippetKind.LinePrefix),
    FormatSnippet("==", "== ", kind = SnippetKind.LinePrefix),
    FormatSnippet("[]", "[", "]", kind = SnippetKind.Wrap),
    FormatSnippet("{}", "{", "}", kind = SnippetKind.Wrap),
    FormatSnippet("*B*", "*", "*", kind = SnippetKind.Wrap),
    FormatSnippet("_I_", "_", "_", kind = SnippetKind.Wrap),
    FormatSnippet("frac", "frac(", ", )", kind = SnippetKind.Wrap),
    FormatSnippet("^", "^", kind = SnippetKind.Raw),
    FormatSnippet("_", "_", kind = SnippetKind.Raw),
    FormatSnippet("→", "-> ", kind = SnippetKind.Raw),
    FormatSnippet("+", "+ ", kind = SnippetKind.LinePrefix),
    FormatSnippet("-", "- ", kind = SnippetKind.LinePrefix),
    FormatSnippet("quote", "#quote[", "]", kind = SnippetKind.Wrap),
    FormatSnippet("` `", "`", "`", kind = SnippetKind.Wrap),
    FormatSnippet("```", "```\n", "\n```", kind = SnippetKind.Wrap),
    FormatSnippet("\\", "\\", kind = SnippetKind.Raw),
    FormatSnippet("⇥", "  ", kind = SnippetKind.Raw)
)

val kMarkdownSnippets = listOf(
    FormatSnippet("#", "# ", kind = SnippetKind.LinePrefix, accent = true),
    FormatSnippet("##", "## ", kind = SnippetKind.LinePrefix),
    FormatSnippet("**B**", "**", "**", kind = SnippetKind.Wrap, accent = true),
    FormatSnippet("*I*", "*", "*", kind = SnippetKind.Wrap),
    FormatSnippet("$ $", "$", "$", kind = SnippetKind.Wrap, accent = true),
    FormatSnippet("$$", "\n$$\n", "\n$$\n", kind = SnippetKind.Wrap, accent = true),
    FormatSnippet("` `", "`", "`", kind = SnippetKind.Wrap),
    FormatSnippet("```", "```\n", "\n```", kind = SnippetKind.Wrap),
    FormatSnippet("[]()", "[", "](https://)", kind = SnippetKind.Wrap),
    FormatSnippet(">", "> ", kind = SnippetKind.LinePrefix),
    FormatSnippet("-", "- ", kind = SnippetKind.LinePrefix),
    FormatSnippet("1.", "1. ", kind = SnippetKind.LinePrefix),
    FormatSnippet("[ ]", "- [ ] ", kind = SnippetKind.LinePrefix),
    FormatSnippet("---", "\n---\n", kind = SnippetKind.Raw),
    FormatSnippet("|", " | ", kind = SnippetKind.Raw),
    FormatSnippet("\\", "\\", kind = SnippetKind.Raw),
    FormatSnippet("⇥", "  ", kind = SnippetKind.Raw)
)

fun applyFormatSnippet(value: TextFieldValue, snippet: FormatSnippet): TextFieldValue {
    val text = value.text
    val start = minOf(value.selection.start, value.selection.end).coerceIn(0, text.length)
    val end = maxOf(value.selection.start, value.selection.end).coerceIn(0, text.length)

    return when (snippet.kind) {
        SnippetKind.LinePrefix -> {
            val lineStart = text.lastIndexOf('\n', (start - 1).coerceAtLeast(0))
                .let { if (start == 0) 0 else if (it < 0) 0 else it + 1 }
            val updated = text.substring(0, lineStart) + snippet.prefix + text.substring(lineStart)
            val delta = snippet.prefix.length
            TextFieldValue(
                text = updated,
                selection = TextRange(start + delta, end + delta)
            )
        }
        SnippetKind.Raw -> {
            val updated = text.substring(0, start) + snippet.prefix + snippet.suffix + text.substring(end)
            val caret = start + snippet.prefix.length
            TextFieldValue(text = updated, selection = TextRange(caret))
        }
        SnippetKind.Wrap -> {
            val selected = text.substring(start, end)
            val updated = text.substring(0, start) + snippet.prefix + selected + snippet.suffix + text.substring(end)
            val newSel = if (selected.isEmpty()) {
                TextRange(start + snippet.prefix.length)
            } else {
                TextRange(start + snippet.prefix.length + selected.length + snippet.suffix.length)
            }
            TextFieldValue(text = updated, selection = newSel)
        }
    }
}

/**
 * Custom Typst & Markdown Keyboard Accessory Toolbar:
 * Rides cleanly above the mobile soft keyboard (via imePadding) and stays non-focusable
 * (`canFocus = false`) so tapping any syntax shortcut never dismisses Gboard / iOS keyboard.
 */
@Composable
fun ComposeKeyboardToolbar(
    format: ComposeFormat,
    canUndo: Boolean,
    onUndo: () -> Unit,
    onSnippet: (FormatSnippet) -> Unit,
    modifier: Modifier = Modifier
) {
    if (format == ComposeFormat.Plain) return

    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val snippets = if (format == ComposeFormat.Typst) kTypstSnippets else kMarkdownSnippets

    val barShape = when (style) {
        MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
        MaterialDesignStyle.M3Expressive -> RoundedCornerShape(18.dp)
        MaterialDesignStyle.M3Baseline -> RoundedCornerShape(12.dp)
    }
    val barBg = when (style) {
        MaterialDesignStyle.M2Classic -> if (isDark) m2DarkSurfaceColor(4.dp) else Color(0xFFF3F3F3)
        MaterialDesignStyle.M3Expressive -> MaterialTheme.colorScheme.surfaceContainerHigh
        MaterialDesignStyle.M3Baseline -> MaterialTheme.colorScheme.surfaceContainer
    }

    Surface(
        color = barBg,
        shape = barShape,
        shadowElevation = if (style == MaterialDesignStyle.M2Classic) 2.dp else 0.dp,
        border = if (style == MaterialDesignStyle.M2Classic)
            BorderStroke(0.5.dp, MaterialTheme.colorScheme.outlineVariant)
        else null,
        modifier = modifier
            .fillMaxWidth()
            .focusProperties { canFocus = false }
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(5.dp),
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState())
                .padding(horizontal = 8.dp, vertical = 6.dp)
        ) {
            ToolbarActionKey(
                enabled = canUndo,
                style = style,
                accent = false,
                onClick = onUndo
            ) {
                Icon(
                    Icons.AutoMirrored.Filled.Undo,
                    contentDescription = "Undo",
                    modifier = Modifier.size(17.dp)
                )
            }

            Box(
                modifier = Modifier
                    .width(1.dp)
                    .height(22.dp)
                    .background(MaterialTheme.colorScheme.outlineVariant)
            )

            for (snippet in snippets) {
                ToolbarActionKey(
                    enabled = true,
                    style = style,
                    accent = snippet.accent,
                    onClick = { onSnippet(snippet) }
                ) {
                    Text(
                        snippet.label,
                        fontFamily = FontFamily.Monospace,
                        fontSize = 13.sp,
                        fontWeight = if (snippet.accent) FontWeight.Bold else FontWeight.SemiBold,
                        maxLines = 1,
                        softWrap = false
                    )
                }
            }
        }
    }
}

@Composable
private fun ToolbarActionKey(
    enabled: Boolean,
    style: MaterialDesignStyle,
    accent: Boolean,
    onClick: () -> Unit,
    content: @Composable () -> Unit
) {
    val isDark = LocalIsDarkTheme.current
    val interaction = remember { MutableInteractionSource() }
    val pressed by interaction.collectIsPressedAsState()
    val scale by animateFloatAsState(
        targetValue = if (pressed && style == MaterialDesignStyle.M3Expressive) 0.90f else 1f,
        animationSpec = MaterialMotion.expressiveFastSpatial(),
        label = "kbdKeyScale"
    )

    val keyShape = when (style) {
        MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
        MaterialDesignStyle.M3Expressive -> CircleShape
        MaterialDesignStyle.M3Baseline -> RoundedCornerShape(10.dp)
    }
    val bg = when {
        !enabled -> Color.Transparent
        accent -> MaterialTheme.colorScheme.primaryContainer
        style == MaterialDesignStyle.M2Classic -> if (isDark) m2DarkSurfaceColor(8.dp) else Color.White
        else -> MaterialTheme.colorScheme.surface
    }
    val fg = when {
        !enabled -> MaterialTheme.colorScheme.onSurface.copy(alpha = 0.34f)
        accent -> MaterialTheme.colorScheme.onPrimaryContainer
        else -> MaterialTheme.colorScheme.onSurface
    }

    Surface(
        color = bg,
        contentColor = fg,
        shape = keyShape,
        shadowElevation = if (style == MaterialDesignStyle.M2Classic && enabled) 1.dp else 0.dp,
        border = if (style != MaterialDesignStyle.M3Expressive && enabled)
            BorderStroke(0.5.dp, MaterialTheme.colorScheme.outlineVariant)
        else null,
        modifier = Modifier
            .height(34.dp)
            .widthIn(min = 36.dp)
            .scale(scale)
            .focusProperties { canFocus = false }
            .clip(keyShape)
            .clickable(
                enabled = enabled,
                interactionSource = interaction,
                indication = null,
                onClick = onClick
            )
    ) {
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier.padding(horizontal = 10.dp)
        ) {
            content()
        }
    }
}
