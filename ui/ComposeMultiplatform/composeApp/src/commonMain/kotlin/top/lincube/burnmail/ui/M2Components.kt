package top.lincube.burnmail.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Clear
import androidx.compose.material.icons.filled.Menu
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import top.lincube.burnmail.theme.LocalIsDarkTheme
import top.lincube.burnmail.theme.MaterialMotion
import top.lincube.burnmail.theme.m2DarkSurfaceColor

/**
 * Authentic Material Design 2 Surface:
 * - Light theme: pure #FFFFFF surface with real z-space drop shadowElevation (NO M3 tonal tint!)
 * - Dark theme: exact #121212 + white overlay percentage per Google's M2 Dark Theme elevation table
 */
@Composable
fun M2ElevatedSurface(
    elevation: Dp,
    shape: Shape = RoundedCornerShape(4.dp),
    border: BorderStroke? = null,
    modifier: Modifier = Modifier,
    content: @Composable () -> Unit
) {
    val isDark = LocalIsDarkTheme.current
    val bg = if (isDark) m2DarkSurfaceColor(elevation) else Color.White
    Surface(
        color = bg,
        shadowElevation = elevation,
        tonalElevation = 0.dp,
        shape = shape,
        border = border,
        modifier = modifier,
        content = content
    )
}

/**
 * Classic Gmail M2 Floating Search Bar (48dp, 8dp rounded card, 3dp shadow elevation):
 * Hamburger menu on left | "Search in mail" input | Sync action | Circular account avatar / Settings
 */
@Composable
fun M2GmailSearchBar(
    query: String,
    onQueryChange: (String) -> Unit,
    placeholder: String,
    showMenuButton: Boolean,
    onMenuClick: () -> Unit,
    onSyncClick: () -> Unit,
    syncing: Boolean,
    avatarInitial: String,
    onAccountClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    val isDark = LocalIsDarkTheme.current
    M2ElevatedSurface(
        elevation = 3.dp,
        shape = RoundedCornerShape(8.dp),
        border = if (!isDark) BorderStroke(0.5.dp, Color(0xFFE0E0E0)) else null,
        modifier = modifier.fillMaxWidth().height(48.dp)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxSize().padding(horizontal = 6.dp)
        ) {
            if (showMenuButton) {
                IconButton(onClick = onMenuClick) {
                    Icon(
                        Icons.Default.Menu,
                        contentDescription = "Open navigation drawer",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            } else {
                Spacer(Modifier.width(12.dp))
            }

            Box(
                contentAlignment = Alignment.CenterStart,
                modifier = Modifier.weight(1f).padding(horizontal = 4.dp)
            ) {
                if (query.isEmpty()) {
                    Text(
                        placeholder,
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                BasicTextField(
                    value = query,
                    onValueChange = onQueryChange,
                    singleLine = true,
                    textStyle = MaterialTheme.typography.bodyLarge.copy(
                        color = MaterialTheme.colorScheme.onSurface
                    ),
                    cursorBrush = SolidColor(MaterialTheme.colorScheme.primary),
                    modifier = Modifier.fillMaxWidth()
                )
            }

            if (query.isNotEmpty()) {
                IconButton(onClick = { onQueryChange("") }) {
                    Icon(Icons.Default.Clear, contentDescription = "Clear search")
                }
            } else {
                IconButton(onClick = onSyncClick, enabled = !syncing) {
                    Icon(
                        Icons.Default.Refresh,
                        contentDescription = "Sync",
                        tint = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }

            // Iconic Gmail M2 circular monogram avatar in the search bar trailing slot
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .padding(end = 6.dp)
                    .size(30.dp)
                    .clip(CircleShape)
                    .background(MaterialTheme.colorScheme.primary)
                    .clickable(onClick = onAccountClick)
            ) {
                if (avatarInitial.isNotEmpty()) {
                    Text(
                        avatarInitial,
                        color = MaterialTheme.colorScheme.onPrimary,
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Medium
                    )
                } else {
                    Icon(
                        Icons.Default.Settings,
                        contentDescription = "Accounts & Settings",
                        tint = MaterialTheme.colorScheme.onPrimary,
                        modifier = Modifier.size(16.dp)
                    )
                }
            }
        }
    }
}

/**
 * Authentic Material Design 2 Navigation Drawer Item:
 * Flush to the left edge with RoundedCornerShape(topEnd = 24.dp, bottomEnd = 24.dp) active pill!
 */
@Composable
fun M2DrawerItem(
    label: String,
    icon: ImageVector,
    selected: Boolean,
    badgeCount: Int = 0,
    onClick: () -> Unit
) {
    val pillShape = RoundedCornerShape(topEnd = 24.dp, bottomEnd = 24.dp)
    val bgColor by animateColorAsState(
        targetValue = if (selected) MaterialTheme.colorScheme.primaryContainer else Color.Transparent,
        animationSpec = MaterialMotion.m2Standard(180),
        label = "m2DrawerBg"
    )
    val fgColor by animateColorAsState(
        targetValue = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
        animationSpec = MaterialMotion.m2Standard(180),
        label = "m2DrawerFg"
    )

    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier
            .fillMaxWidth()
            .padding(end = 12.dp, top = 1.dp, bottom = 1.dp)
            .height(44.dp)
            .clip(pillShape)
            .background(bgColor)
            .clickable(onClick = onClick)
            .padding(start = 18.dp, end = 16.dp)
    ) {
        Icon(
            icon,
            contentDescription = null,
            tint = if (selected) fgColor else MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.size(20.dp)
        )
        Spacer(Modifier.width(18.dp))
        Text(
            label,
            style = MaterialTheme.typography.titleSmall,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Medium,
            color = fgColor,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f)
        )
        if (badgeCount > 0) {
            Text(
                badgeCount.toString(),
                style = MaterialTheme.typography.labelMedium,
                fontWeight = FontWeight.Bold,
                color = fgColor
            )
        }
    }
}

/**
 * Authentic Gmail Material Design 2 Elevated White/Surface Pill Compose FAB (6dp elevation shadow)
 */
@Composable
fun M2ComposeFab(
    label: String = "Compose",
    onClick: () -> Unit,
    modifier: Modifier = Modifier
) {
    val isDark = LocalIsDarkTheme.current
    val bg = if (isDark) m2DarkSurfaceColor(6.dp) else Color.White
    Surface(
        onClick = onClick,
        color = bg,
        contentColor = MaterialTheme.colorScheme.primary,
        shadowElevation = 6.dp,
        tonalElevation = 0.dp,
        shape = RoundedCornerShape(28.dp),
        border = if (!isDark) BorderStroke(0.5.dp, Color(0xFFE0E0E0)) else null,
        modifier = modifier.height(48.dp)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.padding(start = 16.dp, end = 20.dp)
        ) {
            Icon(
                Icons.Default.Add,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.primary,
                modifier = Modifier.size(24.dp)
            )
            Spacer(Modifier.width(10.dp))
            Text(
                label,
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.Medium,
                color = MaterialTheme.colorScheme.onSurface
            )
        }
    }
}

/**
 * Classic Material Design 2 Primary Tabs (48dp height, uppercase label, 2dp solid bottom indicator)
 */
@Composable
fun M2FilterTabBar(
    labels: List<String>,
    selectedIndex: Int,
    onSelect: (Int) -> Unit,
    modifier: Modifier = Modifier
) {
    val isDark = LocalIsDarkTheme.current
    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .height(42.dp)
                .background(if (isDark) Color(0xFF121212) else Color.White)
        ) {
            labels.forEachIndexed { idx, label ->
                val selected = idx == selectedIndex
                val fg by animateColorAsState(
                    targetValue = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                    animationSpec = MaterialMotion.m2Standard(180),
                    label = "m2TabFg"
                )
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .clickable { onSelect(idx) }
                ) {
                    Text(
                        label.uppercase(),
                        style = MaterialTheme.typography.labelLarge,
                        color = fg,
                        maxLines = 1
                    )
                    if (selected) {
                        Box(
                            modifier = Modifier
                                .align(Alignment.BottomCenter)
                                .fillMaxWidth()
                                .height(2.5.dp)
                                .background(MaterialTheme.colorScheme.primary)
                        )
                    }
                }
            }
        }
        HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
    }
}

/**
 * Authentic Material Design 2 Contained Button (4dp corners, 2dp shadow, ALL-CAPS Medium label)
 */
@Composable
fun M2ContainedButton(
    text: String,
    onClick: () -> Unit,
    enabled: Boolean = true,
    modifier: Modifier = Modifier
) {
    Button(
        onClick = onClick,
        enabled = enabled,
        shape = RoundedCornerShape(4.dp),
        elevation = ButtonDefaults.buttonElevation(defaultElevation = 2.dp, pressedElevation = 6.dp),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 8.dp),
        modifier = modifier.height(36.dp)
    ) {
        Text(text.uppercase(), style = MaterialTheme.typography.labelLarge)
    }
}

/**
 * Authentic Material Design 2 Outlined Button (4dp corners, 1dp hairline border, ALL-CAPS label)
 */
@Composable
fun M2OutlinedButton(
    text: String,
    onClick: () -> Unit,
    enabled: Boolean = true,
    modifier: Modifier = Modifier
) {
    OutlinedButton(
        onClick = onClick,
        enabled = enabled,
        shape = RoundedCornerShape(4.dp),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline),
        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 8.dp),
        modifier = modifier.height(36.dp)
    ) {
        Text(text.uppercase(), style = MaterialTheme.typography.labelLarge)
    }
}
