package top.lincube.burnmail.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.ui.unit.IntOffset
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.Forward
import androidx.compose.material.icons.automirrored.filled.Notes
import androidx.compose.material.icons.automirrored.filled.Reply
import androidx.compose.material.icons.automirrored.filled.Send
import androidx.compose.material.icons.automirrored.filled.Subject
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import burnmailcmp.composeapp.generated.resources.Res
import burnmailcmp.composeapp.generated.resources.burnmail_md2
import burnmailcmp.composeapp.generated.resources.burnmail_md3
import burnmailcmp.composeapp.generated.resources.burnmail_md3e
import kotlinx.coroutines.launch
import org.jetbrains.compose.resources.DrawableResource
import org.jetbrains.compose.resources.painterResource
import top.lincube.burnmail.core.*
import top.lincube.burnmail.theme.*

fun eraBrandDrawable(style: MaterialDesignStyle): DrawableResource = when (style) {
    MaterialDesignStyle.M2Classic -> Res.drawable.burnmail_md2
    MaterialDesignStyle.M3Baseline -> Res.drawable.burnmail_md3
    MaterialDesignStyle.M3Expressive -> Res.drawable.burnmail_md3e
}

@Composable
fun BurnMailApp(
    initialStyleOverride: MaterialDesignStyle? = null,
    incomingDeepLinkUri: String? = null,
    onDeepLinkConsumed: () -> Unit = {},
    onDesignStyleChanged: (MaterialDesignStyle) -> Unit = {}
) {
    val scope = rememberCoroutineScope()
    val state = remember { BurnMailState(scope) }

    LaunchedEffect(initialStyleOverride) {
        if (initialStyleOverride != null && state.settings.designStyle != initialStyleOverride) {
            state.updateSettings(state.settings.copy(designStyle = initialStyleOverride))
        }
    }

    LaunchedEffect(incomingDeepLinkUri) {
        if (!incomingDeepLinkUri.isNullOrBlank()) {
            state.handleIncomingDeepLink(incomingDeepLinkUri)
            onDeepLinkConsumed()
        }
    }

    LaunchedEffect(state.settings.designStyle) {
        onDesignStyleChanged(state.settings.designStyle)
    }

    DisposableEffect(Unit) {
        state.start()
        onDispose { state.dispose() }
    }

    BurnMailTheme(settings = state.settings) {
        val style = LocalMaterialDesignStyle.current
        val snackbarHostState = remember { SnackbarHostState() }
        LaunchedEffect(state.snackbarMessage) {
            state.snackbarMessage?.let { msg ->
                snackbarHostState.showSnackbar(msg)
                state.snackbarMessage = null
            }
        }

        val drawerState = rememberDrawerState(DrawerValue.Closed)

        BoxWithConstraints(
            modifier = Modifier
                .fillMaxSize()
                .background(MaterialTheme.colorScheme.background)
        ) {
            // Google Material 3 Adaptive Window Size Classes:
            // - Compact (< 600dp): 1-pane + ModalNavigationDrawer + Floating Action Button
            // - Medium (600dp..959dp): Permanent NavigationRail (with Compose FAB) + 1-pane (<780dp) or 2-pane (>=780dp)
            // - Expanded (>= 960dp): Full 3-pane adaptive desktop layout
            val isExpanded = maxWidth >= 960.dp
            val isMedium = maxWidth >= 600.dp && maxWidth < 960.dp
            val isMediumTwoPane = maxWidth >= 780.dp && maxWidth < 960.dp
            val isSingleContentPane = !isExpanded && !isMediumTwoPane
            val isCompactPhone = !isExpanded && !isMedium
            val hasCompactBottomNav = isCompactPhone && style != MaterialDesignStyle.M2Classic

            LaunchedEffect(isSingleContentPane, state.composeOpen) {
                if (isSingleContentPane && state.composeOpen) {
                    state.compactPane = CompactPane.Compose
                } else if (isSingleContentPane && !state.composeOpen && state.compactPane == CompactPane.Compose) {
                    state.compactPane = if (state.activeMessage != null) CompactPane.Reading else CompactPane.List
                }
            }

            if (isExpanded) {
                val sidebarW = if (maxWidth >= 1140.dp) {
                    if (style == MaterialDesignStyle.M3Expressive) 264.dp else 252.dp
                } else 236.dp
                val listW = if (maxWidth >= 1140.dp) 356.dp else 312.dp
                Scaffold(
                    containerColor = MaterialTheme.colorScheme.background,
                    snackbarHost = { SnackbarHost(snackbarHostState) }
                ) { innerPadding ->
                    Row(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding)
                            .imePadding()
                    ) {
                        FolderSidebar(
                            state = state,
                            onCloseDrawer = null,
                            useCompactNavTabs = false,
                            modifier = Modifier.width(sidebarW).fillMaxHeight()
                        )
                        VerticalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                        MessageListPane(
                            state = state,
                            showMenuButton = false,
                            showSettingsAction = false,
                            hasBottomFabClearance = false,
                            onOpenDrawer = {},
                            modifier = Modifier.width(listW).fillMaxHeight()
                        )
                        VerticalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                        DetailOrComposePane(
                            state = state,
                            showBackButton = false,
                            modifier = Modifier.weight(1f).fillMaxHeight()
                        )
                    }
                }
            } else {
                val showBottomNavNow = hasCompactBottomNav && (
                    state.compactPane == CompactPane.List ||
                        state.compactPane == CompactPane.Drafts ||
                        state.compactPane == CompactPane.Settings
                    )
                ModalNavigationDrawer(
                    drawerState = drawerState,
                    drawerContent = {
                        ModalDrawerSheet(
                            drawerContainerColor = if (style == MaterialDesignStyle.M2Classic) {
                                if (LocalIsDarkTheme.current) m2DarkSurfaceColor(16.dp) else Color.White
                            } else {
                                MaterialTheme.colorScheme.surfaceContainerLow
                            },
                            drawerShape = if (style == MaterialDesignStyle.M2Classic) {
                                RoundedCornerShape(0.dp)
                            } else {
                                RoundedCornerShape(topEnd = 28.dp, bottomEnd = 28.dp)
                            },
                            modifier = Modifier.width(292.dp)
                        ) {
                            FolderSidebar(
                                state = state,
                                onCloseDrawer = { scope.launch { drawerState.close() } },
                                useCompactNavTabs = hasCompactBottomNav,
                                modifier = Modifier.fillMaxSize()
                            )
                        }
                    }
                ) {
                    Scaffold(
                        containerColor = MaterialTheme.colorScheme.background,
                        snackbarHost = { SnackbarHost(snackbarHostState) },
                        bottomBar = {
                            AnimatedVisibility(
                                visible = showBottomNavNow,
                                enter = slideInVertically(
                                    animationSpec = if (style == MaterialDesignStyle.M3Expressive)
                                        MaterialMotion.expressiveDefaultSpatial()
                                    else MaterialMotion.m2Standard(200)
                                ) { it } + fadeIn(animationSpec = tween(160)),
                                exit = slideOutVertically(
                                    animationSpec = MaterialMotion.m2Standard(180)
                                ) { it } + fadeOut(animationSpec = tween(120))
                            ) {
                                BurnMailCompactBottomBar(state = state)
                            }
                        }
                    ) { innerPadding ->
                        Box(
                            modifier = Modifier
                                .fillMaxSize()
                                .padding(innerPadding)
                                .consumeWindowInsets(innerPadding)
                                .imePadding()
                        ) {
                            Row(modifier = Modifier.fillMaxSize()) {
                                if (isMedium) {
                                    AdaptiveNavigationRail(
                                        state = state,
                                        onOpenDrawer = { scope.launch { drawerState.open() } },
                                        modifier = Modifier.fillMaxHeight()
                                    )
                                    VerticalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                                }

                                if (isMediumTwoPane) {
                                    MessageListPane(
                                        state = state,
                                        showMenuButton = false,
                                        showSettingsAction = false,
                                        hasBottomFabClearance = false,
                                        onOpenDrawer = { scope.launch { drawerState.open() } },
                                        modifier = Modifier.weight(0.43f).fillMaxHeight()
                                    )
                                    VerticalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                                    DetailOrComposePane(
                                        state = state,
                                        showBackButton = false,
                                        modifier = Modifier.weight(0.57f).fillMaxHeight()
                                    )
                                } else {
                                    AnimatedContent(
                                        targetState = state.compactPane,
                                        modifier = Modifier.weight(1f).fillMaxHeight(),
                                        transitionSpec = {
                                            val spatialOffset = if (style == MaterialDesignStyle.M3Expressive)
                                                MaterialMotion.expressiveDefaultSpatial<IntOffset>()
                                            else MaterialMotion.m2Standard<IntOffset>(240)
                                            val spatialScale = if (style == MaterialDesignStyle.M3Expressive)
                                                MaterialMotion.expressiveDefaultSpatial<Float>()
                                            else MaterialMotion.m2Standard<Float>(240)
                                            val fadeSpec = if (style == MaterialDesignStyle.M3Expressive)
                                                MaterialMotion.expressiveFastEffects<Float>()
                                            else tween<Float>(180)

                                            val tabPanes = setOf(CompactPane.List, CompactPane.Drafts, CompactPane.Settings)
                                            when {
                                                initialState in tabPanes && targetState in tabPanes -> {
                                                    fadeIn(animationSpec = fadeSpec) togetherWith fadeOut(animationSpec = fadeSpec)
                                                }
                                                targetState == CompactPane.Compose -> {
                                                    (slideInVertically(animationSpec = spatialOffset) { it / 4 } +
                                                        scaleIn(initialScale = 0.90f, animationSpec = spatialScale) +
                                                        fadeIn(animationSpec = fadeSpec)) togetherWith
                                                        (scaleOut(targetScale = 0.96f, animationSpec = spatialScale) +
                                                            fadeOut(animationSpec = fadeSpec))
                                                }
                                                initialState == CompactPane.Compose -> {
                                                    (scaleIn(initialScale = 0.96f, animationSpec = spatialScale) +
                                                        fadeIn(animationSpec = fadeSpec)) togetherWith
                                                        (slideOutVertically(animationSpec = spatialOffset) { it / 4 } +
                                                            scaleOut(targetScale = 0.90f, animationSpec = spatialScale) +
                                                            fadeOut(animationSpec = fadeSpec))
                                                }
                                                targetState == CompactPane.Reading -> {
                                                    (slideInHorizontally(animationSpec = spatialOffset) { it / 4 } +
                                                        fadeIn(animationSpec = fadeSpec)) togetherWith
                                                        (slideOutHorizontally(animationSpec = spatialOffset) { -it / 6 } +
                                                            fadeOut(animationSpec = fadeSpec))
                                                }
                                                else -> {
                                                    (slideInHorizontally(animationSpec = spatialOffset) { -it / 4 } +
                                                        fadeIn(animationSpec = fadeSpec)) togetherWith
                                                        (slideOutHorizontally(animationSpec = spatialOffset) { it / 4 } +
                                                            fadeOut(animationSpec = fadeSpec))
                                                }
                                            }
                                        },
                                        label = "compactPaneTransition"
                                    ) { pane ->
                                        when (pane) {
                                            CompactPane.List -> MessageListPane(
                                                state = state,
                                                showMenuButton = !isMedium,
                                                showSettingsAction = !isMedium && !hasCompactBottomNav,
                                                hasBottomFabClearance = !isMedium,
                                                onOpenDrawer = { scope.launch { drawerState.open() } },
                                                modifier = Modifier.fillMaxSize()
                                            )
                                            CompactPane.Drafts -> CompactDraftsPane(
                                                state = state,
                                                showBackButton = !hasCompactBottomNav,
                                                modifier = Modifier.fillMaxSize()
                                            )
                                            CompactPane.Settings -> CompactSettingsPane(
                                                state = state,
                                                showBackButton = !hasCompactBottomNav,
                                                modifier = Modifier.fillMaxSize()
                                            )
                                            CompactPane.Reading, CompactPane.Compose -> DetailOrComposePane(
                                                state = state,
                                                showBackButton = true,
                                                modifier = Modifier.fillMaxSize()
                                            )
                                        }
                                    }
                                }
                            }

                            // Compact-only bottom-end FAB overlaid cleanly above the list / drafts pane
                            AnimatedVisibility(
                                visible = !isMedium && (state.compactPane == CompactPane.List || state.compactPane == CompactPane.Drafts),
                                enter = scaleIn(
                                    initialScale = 0.72f,
                                    animationSpec = if (style == MaterialDesignStyle.M3Expressive)
                                        MaterialMotion.expressiveFastSpatial()
                                    else MaterialMotion.m2Standard(200)
                                ) + fadeIn(animationSpec = MaterialMotion.m2Standard(160)),
                                exit = scaleOut(
                                    targetScale = 0.72f,
                                    animationSpec = MaterialMotion.m2Standard(150)
                                ) + fadeOut(animationSpec = MaterialMotion.m2Standard(120)),
                                modifier = Modifier
                                    .align(Alignment.BottomEnd)
                                    .padding(end = 16.dp, bottom = 16.dp)
                            ) {
                                if (state.compactPane == CompactPane.Drafts) {
                                    FloatingActionButton(
                                        onClick = { state.openCompose() },
                                        shape = RoundedCornerShape(16.dp),
                                        containerColor = MaterialTheme.colorScheme.secondaryContainer,
                                        contentColor = MaterialTheme.colorScheme.onSecondaryContainer,
                                        modifier = Modifier.size(56.dp)
                                    ) {
                                        Icon(Icons.Default.Edit, contentDescription = "New Draft")
                                    }
                                } else {
                                    when (style) {
                                        MaterialDesignStyle.M2Classic -> M2ComposeFab(
                                            label = "Compose",
                                            onClick = { state.openCompose() }
                                        )
                                        MaterialDesignStyle.M3Expressive -> ExtendedFloatingActionButton(
                                            onClick = { state.openCompose() },
                                            shape = RoundedCornerShape(20.dp),
                                            containerColor = MaterialTheme.colorScheme.primary,
                                            contentColor = MaterialTheme.colorScheme.onPrimary,
                                            elevation = FloatingActionButtonDefaults.elevation(defaultElevation = 4.dp),
                                            icon = { Icon(Icons.Default.Edit, contentDescription = null) },
                                            text = {
                                                Text(
                                                    "Compose",
                                                    style = MaterialTheme.typography.titleSmall,
                                                    fontWeight = FontWeight.Bold
                                                )
                                            },
                                            modifier = Modifier.height(60.dp)
                                        )
                                        MaterialDesignStyle.M3Baseline -> ExtendedFloatingActionButton(
                                            onClick = { state.openCompose() },
                                            icon = { Icon(Icons.Default.Edit, contentDescription = "New Mail") },
                                            text = { Text("New Mail") }
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if (state.settingsOpen) {
                SettingsDialog(
                    state = state,
                    onDismiss = { state.settingsOpen = false }
                )
            }

            if (state.exportQrDialogOpen) {
                ExportConfigQrDialog(
                    state = state,
                    onDismiss = { state.exportQrDialogOpen = false }
                )
            }

            if (state.importDialogOpen) {
                ImportConfigDialog(
                    state = state,
                    onDismiss = {
                        state.importDialogOpen = false
                        state.resetImportTransferState()
                    }
                )
            }
        }
    }
}

private fun folderIcon(role: Int): ImageVector = when (role) {
    FolderRoles.INBOX -> Icons.Default.Inbox
    FolderRoles.SENT -> Icons.AutoMirrored.Filled.Send
    FolderRoles.DRAFTS -> Icons.Default.Drafts
    FolderRoles.TRASH -> Icons.Default.Delete
    FolderRoles.JUNK -> Icons.Default.Report
    FolderRoles.ARCHIVE -> Icons.Default.Archive
    else -> Icons.Default.Folder
}

/**
 * Google Material 3 Adaptive Navigation Rail for Medium window sizes (600dp..959dp):
 * - Menu button to expand full ModalNavigationDrawer (all accounts + era switcher)
 * - Era-authentic Compose FAB right inside the Rail header (Cookie9Sided in MD3E!)
 * - Quick folder icon destinations (All Inboxes + active account's core folders)
 * - Settings trigger anchored at bottom
 */
@Composable
private fun AdaptiveNavigationRail(
    state: BurnMailState,
    onOpenDrawer: () -> Unit,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val railBg = when (style) {
        MaterialDesignStyle.M2Classic -> if (isDark) m2DarkSurfaceColor(4.dp) else Color.White
        else -> MaterialTheme.colorScheme.surfaceContainerLow
    }

    NavigationRail(
        containerColor = railBg,
        modifier = modifier.width(80.dp),
        header = {
            Column(
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.padding(top = 8.dp, bottom = 12.dp)
            ) {
                IconButton(onClick = onOpenDrawer) {
                    Icon(Icons.Default.Menu, contentDescription = "Expand drawer")
                }
                when (style) {
                    MaterialDesignStyle.M3Expressive -> ExpressiveCookieFab(
                        icon = Icons.Default.Edit,
                        contentDescription = "New Mail",
                        lobes = 9,
                        size = 52.dp,
                        onClick = { state.openCompose() }
                    )
                    MaterialDesignStyle.M2Classic -> FloatingActionButton(
                        onClick = { state.openCompose() },
                        shape = CircleShape,
                        containerColor = if (isDark) m2DarkSurfaceColor(6.dp) else Color.White,
                        contentColor = MaterialTheme.colorScheme.primary,
                        elevation = FloatingActionButtonDefaults.elevation(defaultElevation = 4.dp),
                        modifier = Modifier.size(48.dp)
                    ) {
                        Icon(Icons.Default.Add, contentDescription = "Compose")
                    }
                    MaterialDesignStyle.M3Baseline -> FloatingActionButton(
                        onClick = { state.openCompose() },
                        containerColor = MaterialTheme.colorScheme.primaryContainer,
                        contentColor = MaterialTheme.colorScheme.onPrimaryContainer,
                        modifier = Modifier.size(52.dp)
                    ) {
                        Icon(Icons.Default.Edit, contentDescription = "New Mail")
                    }
                }
            }
        }
    ) {
        NavigationRailItem(
            selected = state.activeNav.isUnified,
            onClick = { state.selectNav(NavSelection(isUnified = true, label = "All Inboxes")) },
            icon = { Icon(Icons.Default.AllInbox, contentDescription = "All Inboxes") },
            label = { Text("All", maxLines = 1) }
        )

        val primaryAcc = state.accounts.firstOrNull()
        val folders = if (primaryAcc != null) state.foldersByAccount[primaryAcc.accountId].orEmpty().take(4) else emptyList()
        for (folder in folders) {
            val selected = !state.activeNav.isUnified &&
                state.activeNav.accountId == primaryAcc?.accountId &&
                state.activeNav.folderId == folder.folderId
            NavigationRailItem(
                selected = selected,
                onClick = {
                    if (primaryAcc != null) {
                        state.selectNav(
                            NavSelection(
                                isUnified = false,
                                accountId = primaryAcc.accountId,
                                folderId = folder.folderId,
                                label = folder.displayName
                            )
                        )
                    }
                },
                icon = { Icon(folderIcon(folder.role), contentDescription = folder.displayName) },
                label = { Text(folder.displayName, maxLines = 1, overflow = TextOverflow.Ellipsis) }
            )
        }

        Spacer(Modifier.weight(1f))

        IconButton(
            onClick = { state.settingsOpen = true },
            modifier = Modifier.padding(bottom = 12.dp)
        ) {
            Icon(Icons.Default.Settings, contentDescription = "Settings")
        }
    }
}

@Composable
private fun BurnMailCompactBottomBar(
    state: BurnMailState,
    modifier: Modifier = Modifier
) {
    NavigationBar(
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        tonalElevation = 0.dp,
        modifier = modifier
    ) {
        val navColors = NavigationBarItemDefaults.colors(
            indicatorColor = MaterialTheme.colorScheme.secondaryContainer,
            selectedIconColor = MaterialTheme.colorScheme.onSecondaryContainer,
            selectedTextColor = MaterialTheme.colorScheme.onSurface,
            unselectedIconColor = MaterialTheme.colorScheme.onSurfaceVariant,
            unselectedTextColor = MaterialTheme.colorScheme.onSurfaceVariant
        )
        NavigationBarItem(
            selected = state.compactPane == CompactPane.List,
            onClick = {
                if (state.activeNav.isLocalDrafts) {
                    state.selectNav(NavSelection(isUnified = true, label = "All Inboxes"))
                } else {
                    state.composeOpen = false
                    state.compactPane = CompactPane.List
                }
            },
            colors = navColors,
            icon = { Icon(Icons.Default.Inbox, contentDescription = "Inbox") },
            label = { Text("Inbox", maxLines = 1) }
        )
        NavigationBarItem(
            selected = state.compactPane == CompactPane.Drafts,
            onClick = {
                state.composeOpen = false
                state.refreshLocalDrafts()
                state.compactPane = CompactPane.Drafts
            },
            colors = navColors,
            icon = {
                if (state.localDrafts.isNotEmpty()) {
                    BadgedBox(badge = { Badge { Text(state.localDrafts.size.toString()) } }) {
                        Icon(Icons.Default.Drafts, contentDescription = "Drafts")
                    }
                } else {
                    Icon(Icons.Default.Drafts, contentDescription = "Drafts")
                }
            },
            label = { Text("Drafts", maxLines = 1) }
        )
        NavigationBarItem(
            selected = state.compactPane == CompactPane.Settings,
            onClick = {
                state.composeOpen = false
                state.compactPane = CompactPane.Settings
            },
            colors = navColors,
            icon = { Icon(Icons.Default.Settings, contentDescription = "Settings") },
            label = { Text("Settings", maxLines = 1) }
        )
    }
}

@Composable
private fun FolderSidebar(
    state: BurnMailState,
    onCloseDrawer: (() -> Unit)?,
    useCompactNavTabs: Boolean = false,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val bg = when (style) {
        MaterialDesignStyle.M2Classic -> if (isDark) m2DarkSurfaceColor(4.dp) else Color.White
        MaterialDesignStyle.M3Expressive -> MaterialTheme.colorScheme.surfaceContainerLow
        MaterialDesignStyle.M3Baseline -> MaterialTheme.colorScheme.surfaceContainerLow
    }

    Column(
        modifier = modifier
            .background(bg)
            .padding(vertical = 12.dp)
    ) {
        // Brand Header + Settings
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = if (style == MaterialDesignStyle.M2Classic) 18.dp else 16.dp, vertical = 4.dp)
        ) {
            Image(
                painter = painterResource(eraBrandDrawable(style)),
                contentDescription = "BurnMail",
                modifier = Modifier.size(if (style == MaterialDesignStyle.M3Expressive) 36.dp else 30.dp)
            )
            Spacer(Modifier.width(10.dp))
            Text(
                "BurnMail",
                style = MaterialTheme.typography.titleLarge,
                color = if (style == MaterialDesignStyle.M2Classic) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.weight(1f)
            )
            IconButton(onClick = {
                if (useCompactNavTabs) {
                    state.compactPane = CompactPane.Settings
                    onCloseDrawer?.invoke()
                } else {
                    state.settingsOpen = true
                }
            }) {
                Icon(Icons.Default.Settings, contentDescription = "Settings")
            }
        }

        // Quick 1-click Material Era switcher pill right in the sidebar!
        MaterialStyleSwitcherPill(
            current = style,
            onSelect = { state.updateSettings(state.settings.copy(designStyle = it)) },
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp)
        )

        Spacer(Modifier.height(8.dp))

        // Era-authentic Compose CTA:
        // - MD2: Classic Gmail Elevated White Pill FAB (6dp shadow)
        // - MD3 Expressive: Signature Split Button with spinning/morphing format picker!
        // - MD3 Baseline: Standard FilledTonal/Primary button
        Box(modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp)) {
            when (style) {
                MaterialDesignStyle.M2Classic -> M2ComposeFab(
                    label = "Compose",
                    onClick = {
                        state.openCompose()
                        onCloseDrawer?.invoke()
                    }
                )
                MaterialDesignStyle.M3Expressive -> ExpressiveSplitButton(
                    label = "New Mail",
                    icon = Icons.Default.Edit,
                    onPrimaryClick = {
                        state.openCompose()
                        onCloseDrawer?.invoke()
                    },
                    menuItems = listOf(
                        "New Markdown Mail" to {
                            state.openCompose(format = ComposeFormat.Markdown)
                            onCloseDrawer?.invoke()
                        },
                        "New Typst Mail" to {
                            state.openCompose(format = ComposeFormat.Typst)
                            onCloseDrawer?.invoke()
                        },
                        "New Plain Text Mail" to {
                            state.openCompose(format = ComposeFormat.Plain)
                            onCloseDrawer?.invoke()
                        }
                    )
                )
                MaterialDesignStyle.M3Baseline -> Button(
                    onClick = {
                        state.openCompose()
                        onCloseDrawer?.invoke()
                    },
                    shape = RoundedCornerShape(16.dp),
                    modifier = Modifier.fillMaxWidth().height(46.dp)
                ) {
                    Icon(Icons.Default.Edit, contentDescription = null, modifier = Modifier.size(18.dp))
                    Spacer(Modifier.width(8.dp))
                    Text("New Mail")
                }
            }
        }

        Spacer(Modifier.height(10.dp))
        if (style == MaterialDesignStyle.M2Classic) {
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant, modifier = Modifier.padding(bottom = 6.dp))
        }

        LazyColumn(
            modifier = Modifier.weight(1f),
            contentPadding = PaddingValues(
                horizontal = if (style == MaterialDesignStyle.M2Classic) 0.dp else 10.dp
            ),
            verticalArrangement = Arrangement.spacedBy(2.dp)
        ) {
            item {
                if (style == MaterialDesignStyle.M2Classic) {
                    M2DrawerItem(
                        label = "All Inboxes",
                        icon = Icons.Default.AllInbox,
                        selected = state.activeNav.isUnified,
                        onClick = {
                            state.selectNav(NavSelection(isUnified = true, label = "All Inboxes"))
                            onCloseDrawer?.invoke()
                        }
                    )
                } else {
                    NavigationDrawerItem(
                        label = {
                            Text(
                                "All Inboxes",
                                fontWeight = if (state.activeNav.isUnified) FontWeight.Bold else FontWeight.Medium,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        },
                        icon = { Icon(Icons.Default.AllInbox, contentDescription = null) },
                        selected = state.activeNav.isUnified,
                        shape = if (style == MaterialDesignStyle.M3Expressive) CircleShape else RoundedCornerShape(28.dp),
                        onClick = {
                            state.selectNav(NavSelection(isUnified = true, label = "All Inboxes"))
                            onCloseDrawer?.invoke()
                        }
                    )
                }
            }

            item {
                val draftsSelected = if (useCompactNavTabs) state.compactPane == CompactPane.Drafts else state.activeNav.isLocalDrafts
                if (style == MaterialDesignStyle.M2Classic) {
                    M2DrawerItem(
                        label = "Local Drafts",
                        icon = Icons.Default.Drafts,
                        selected = draftsSelected,
                        badgeCount = state.localDrafts.size,
                        onClick = {
                            state.selectNav(NavSelection(isUnified = false, isLocalDrafts = true, folderId = "__LOCAL_DRAFTS__", label = "Local Drafts"))
                            onCloseDrawer?.invoke()
                        }
                    )
                } else {
                    NavigationDrawerItem(
                        label = {
                            Text(
                                "Local Drafts",
                                fontWeight = if (draftsSelected) FontWeight.Bold else FontWeight.Medium,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis
                            )
                        },
                        icon = { Icon(Icons.Default.Drafts, contentDescription = null) },
                        badge = if (state.localDrafts.isNotEmpty()) {
                            { Text(state.localDrafts.size.toString(), fontWeight = FontWeight.SemiBold) }
                        } else null,
                        selected = draftsSelected,
                        shape = if (style == MaterialDesignStyle.M3Expressive) CircleShape else RoundedCornerShape(28.dp),
                        onClick = {
                            if (useCompactNavTabs) {
                                state.refreshLocalDrafts()
                                state.compactPane = CompactPane.Drafts
                            } else {
                                state.selectNav(NavSelection(isUnified = false, isLocalDrafts = true, folderId = "__LOCAL_DRAFTS__", label = "Local Drafts"))
                            }
                            onCloseDrawer?.invoke()
                        }
                    )
                }
            }

            for (acc in state.accounts) {
                item {
                    if (style == MaterialDesignStyle.M2Classic) {
                        HorizontalDivider(
                            color = MaterialTheme.colorScheme.outlineVariant,
                            modifier = Modifier.padding(vertical = 6.dp)
                        )
                    }
                    Text(
                        if (style == MaterialDesignStyle.M2Classic) acc.email.uppercase() else acc.email,
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.padding(start = 18.dp, top = 8.dp, bottom = 4.dp, end = 12.dp)
                    )
                }
                val folders = state.foldersByAccount[acc.accountId].orEmpty().ifEmpty {
                    listOf(FolderInfo("INBOX", "Inbox", FolderRoles.INBOX))
                }
                items(folders, key = { "${acc.accountId}:${it.folderId}" }) { folder ->
                    val selected = !state.activeNav.isUnified &&
                        state.activeNav.accountId == acc.accountId &&
                        state.activeNav.folderId == folder.folderId
                    if (style == MaterialDesignStyle.M2Classic) {
                        M2DrawerItem(
                            label = folder.displayName,
                            icon = folderIcon(folder.role),
                            selected = selected,
                            badgeCount = folder.unreadCount,
                            onClick = {
                                state.selectNav(
                                    NavSelection(false, acc.accountId, folder.folderId, folder.displayName)
                                )
                                onCloseDrawer?.invoke()
                            }
                        )
                    } else {
                        NavigationDrawerItem(
                            label = {
                                Text(
                                    folder.displayName,
                                    fontWeight = if (selected) FontWeight.Bold else FontWeight.Medium,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                            },
                            icon = { Icon(folderIcon(folder.role), contentDescription = null) },
                            badge = if (folder.unreadCount > 0) {
                                { Text(folder.unreadCount.toString(), fontWeight = FontWeight.SemiBold) }
                            } else null,
                            selected = selected,
                            shape = if (style == MaterialDesignStyle.M3Expressive) CircleShape else RoundedCornerShape(28.dp),
                            onClick = {
                                state.selectNav(
                                    NavSelection(false, acc.accountId, folder.folderId, folder.displayName)
                                )
                                onCloseDrawer?.invoke()
                            }
                        )
                    }
                }
            }
        }

        HorizontalDivider(
            color = MaterialTheme.colorScheme.outlineVariant,
            modifier = Modifier.padding(vertical = 8.dp, horizontal = 14.dp)
        )
        Text(
            "${state.statusText}  ·  ${style.displayName}",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = 16.dp)
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun MessageListPane(
    state: BurnMailState,
    showMenuButton: Boolean,
    showSettingsAction: Boolean = showMenuButton,
    hasBottomFabClearance: Boolean = false,
    onOpenDrawer: () -> Unit,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val listBg = if (style == MaterialDesignStyle.M2Classic) {
        if (isDark) Color(0xFF121212) else Color.White
    } else {
        MaterialTheme.colorScheme.surface
    }

    Column(modifier = modifier.background(listBg)) {
        if (style == MaterialDesignStyle.M2Classic) {
            // Iconic Gmail M2 Floating Search Bar (48dp, 8dp rounded, 3dp elevation shadow)
            val firstInitial = state.accounts.firstOrNull()?.let { initialsFor(it.displayName.ifEmpty { it.email }) } ?: ""
            M2GmailSearchBar(
                query = state.searchQuery,
                onQueryChange = { state.searchQuery = it },
                placeholder = "Search in ${state.activeNav.label}",
                showMenuButton = showMenuButton,
                onMenuClick = onOpenDrawer,
                onSyncClick = { state.syncCurrentView() },
                syncing = state.syncing,
                avatarInitial = firstInitial,
                onAccountClick = { state.settingsOpen = true },
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp)
            )

            // Classic M2 ALL | UNREAD | FLAGGED primary tabs with crisp 2.5dp underline indicator
            M2FilterTabBar(
                labels = listOf("All", "Unread", "Flagged"),
                selectedIndex = state.filter.ordinal,
                onSelect = { state.filter = MailFilter.entries[it] }
            )

            if (state.syncing) {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth().height(3.dp))
            }

            // Section subheader (classic Gmail M2 "ALL INBOXES" uppercase muted caption)
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 8.dp)
            ) {
                Text(
                    state.activeNav.label.uppercase(),
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.weight(1f)
                )
                Text(
                    "${state.filteredMessages.size}",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
        } else {
            // M3 Expressive / M3 Baseline header
            TopAppBar(
                colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
                title = {
                    Column {
                        Text(
                            if (showMenuButton && state.activeNav.isUnified) "BurnMail" else state.activeNav.label,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            style = if (style == MaterialDesignStyle.M3Expressive)
                                MaterialTheme.typography.headlineSmall
                            else MaterialTheme.typography.titleLarge
                        )
                        Text(
                            "${state.filteredMessages.size} messages  ·  ${state.statusText}",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                },
                navigationIcon = {
                    if (showMenuButton) {
                        IconButton(onClick = onOpenDrawer) {
                            Icon(Icons.Default.Menu, contentDescription = "Folders")
                        }
                    }
                },
                actions = {
                    if (state.syncing && style == MaterialDesignStyle.M3Expressive) {
                        ExpressiveLoadingIndicator(size = 34.dp, contained = true, modifier = Modifier.padding(end = 6.dp))
                    } else {
                        IconButton(onClick = { state.syncCurrentView() }, enabled = !state.syncing) {
                            Icon(Icons.Default.Sync, contentDescription = "Sync")
                        }
                    }
                    if (showSettingsAction) {
                        IconButton(onClick = { state.settingsOpen = true }) {
                            Icon(Icons.Default.Settings, contentDescription = "Settings")
                        }
                    }
                }
            )

            // Full-pill M3 Search Box (56dp pill with QR scan trigger when empty)
            OutlinedTextField(
                value = state.searchQuery,
                onValueChange = { state.searchQuery = it },
                placeholder = { Text("Search all inboxes") },
                leadingIcon = { Icon(Icons.Default.Search, contentDescription = null) },
                trailingIcon = {
                    if (state.searchQuery.isNotEmpty()) {
                        IconButton(onClick = { state.searchQuery = "" }) {
                            Icon(Icons.Default.Clear, contentDescription = "Clear")
                        }
                    } else if (style == MaterialDesignStyle.M3Expressive) {
                        IconButton(onClick = {
                            state.pendingImportPayload = null
                            state.importDialogOpen = true
                        }) {
                            Icon(Icons.Default.QrCodeScanner, contentDescription = "Scan burnmail:// QR")
                        }
                    }
                },
                singleLine = true,
                shape = CircleShape,
                colors = OutlinedTextFieldDefaults.colors(
                    unfocusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
                    focusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHighest,
                    unfocusedBorderColor = Color.Transparent,
                    focusedBorderColor = MaterialTheme.colorScheme.primary
                ),
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 16.dp, vertical = 6.dp)
            )

            // Filter Selector:
            // - MD3 Expressive: M3E Connected Chip Group (3dp gap, 4dp inner corners, secondaryContainer + check!)
            // - MD3 Baseline: Standard FilterChips
            if (style == MaterialDesignStyle.M3Expressive) {
                ExpressiveConnectedChipGroup(
                    options = listOf("All", "Unread", "Flagged"),
                    selectedIndex = state.filter.ordinal,
                    onSelect = { state.filter = MailFilter.entries[it] },
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 6.dp)
                )
            } else {
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 4.dp)
                ) {
                    FilterChip(selected = state.filter == MailFilter.All, onClick = { state.filter = MailFilter.All }, label = { Text("All") })
                    FilterChip(selected = state.filter == MailFilter.Unread, onClick = { state.filter = MailFilter.Unread }, label = { Text("Unread") })
                    FilterChip(selected = state.filter == MailFilter.Flagged, onClick = { state.filter = MailFilter.Flagged }, label = { Text("Flagged") })
                }
            }

            if (state.syncing) {
                if (style == MaterialDesignStyle.M3Expressive) {
                    ExpressiveWavyLinearProgressIndicator(
                        progress = null,
                        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp)
                    )
                } else if (style == MaterialDesignStyle.M3Baseline) {
                    LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                }
            }
        }

        // Offline Local Drafts List Mode
        if (state.activeNav.isLocalDrafts) {
            val drafts = state.localDrafts.filter { d ->
                val q = state.searchQuery.trim().lowercase()
                q.isEmpty() || d.subject.lowercase().contains(q) ||
                    d.to.lowercase().contains(q) || d.body.lowercase().contains(q)
            }
            if (drafts.isEmpty()) {
                Box(
                    contentAlignment = Alignment.Center,
                    modifier = Modifier.weight(1f).fillMaxWidth().padding(24.dp)
                ) {
                    Column(horizontalAlignment = Alignment.CenterHorizontally) {
                        Icon(Icons.Default.Drafts, contentDescription = null, tint = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.size(44.dp))
                        Spacer(Modifier.height(10.dp))
                        Text("No offline drafts saved", style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        Spacer(Modifier.height(12.dp))
                        FilledTonalButton(onClick = { state.openCompose() }) { Text("New Draft") }
                    }
                }
            } else {
                LazyColumn(
                    modifier = Modifier.weight(1f),
                    contentPadding = PaddingValues(horizontal = 14.dp, vertical = 6.dp),
                    verticalArrangement = Arrangement.spacedBy(if (style == MaterialDesignStyle.M3Expressive) 3.dp else 6.dp)
                ) {
                    itemsIndexed(drafts, key = { _, it -> it.draftId }) { index, draft ->
                        val cardShape = when (style) {
                            MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
                            MaterialDesignStyle.M3Expressive -> expressiveStackedItemShape(index, drafts.size)
                            MaterialDesignStyle.M3Baseline -> RoundedCornerShape(16.dp)
                        }
                        Surface(
                            color = MaterialTheme.colorScheme.surfaceContainerLow,
                            shape = cardShape,
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 72.dp)
                                .clip(cardShape)
                                .clickable { state.openLocalDraft(draft.draftId) }
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp)
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Row(verticalAlignment = Alignment.CenterVertically) {
                                        Text(
                                            draft.subject.ifBlank { "(No Subject)" },
                                            style = MaterialTheme.typography.titleSmall,
                                            fontWeight = FontWeight.SemiBold,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis,
                                            modifier = Modifier.weight(1f)
                                        )
                                        Text(
                                            PlatformServices.formatEpochShort(draft.updatedMs),
                                            style = MaterialTheme.typography.labelSmall,
                                            color = MaterialTheme.colorScheme.onSurfaceVariant
                                        )
                                    }
                                    Text(
                                        buildString {
                                            append(if (draft.to.isBlank()) "No recipient" else "To: ${draft.to}")
                                            append(" · ${draft.format.uppercase()}")
                                            if (draft.attachmentCount > 0) append(" · ${draft.attachmentCount} att")
                                        },
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.primary,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                    if (draft.body.isNotBlank()) {
                                        Text(
                                            draft.body.replace('\n', ' ').take(90),
                                            style = MaterialTheme.typography.bodySmall,
                                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis
                                        )
                                    }
                                }
                                IconButton(onClick = { state.deleteLocalDraft(draft.draftId) }) {
                                    Icon(Icons.Default.DeleteOutline, contentDescription = "Delete Draft")
                                }
                            }
                        }
                    }
                }
            }
            return@Column
        }

        // Message List Content
        val items = state.filteredMessages
        if (items.isEmpty()) {
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier.weight(1f).fillMaxWidth().padding(24.dp)
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    if (style == MaterialDesignStyle.M3Expressive) {
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier
                                .size(78.dp)
                                .clip(ScallopedCookieShape(lobes = 9, depth = 0.095f))
                                .background(MaterialTheme.colorScheme.primaryContainer)
                        ) {
                            Icon(
                                Icons.Default.MarkEmailRead,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.primary,
                                modifier = Modifier.size(34.dp)
                            )
                        }
                    } else {
                        Icon(
                            Icons.Default.MarkEmailRead,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.size(44.dp)
                        )
                    }
                    Spacer(Modifier.height(12.dp))
                    Text(
                        if (state.accounts.isEmpty()) "No account connected yet" else "No messages in this folder",
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    if (state.accounts.isEmpty()) {
                        Spacer(Modifier.height(14.dp))
                        if (style == MaterialDesignStyle.M2Classic) {
                            M2ContainedButton(text = "Manage Accounts", onClick = { state.settingsOpen = true })
                        } else {
                            FilledTonalButton(
                                onClick = { state.settingsOpen = true },
                                shape = if (style == MaterialDesignStyle.M3Expressive) CircleShape else RoundedCornerShape(16.dp)
                            ) {
                                Text("Manage Accounts")
                            }
                        }
                    }
                }
            }
        } else {
            val showAccountBadge = state.activeNav.isUnified && state.accounts.size > 1
            LazyColumn(
                modifier = Modifier.weight(1f),
                contentPadding = PaddingValues(
                    start = if (style == MaterialDesignStyle.M3Expressive) 16.dp else 0.dp,
                    end = if (style == MaterialDesignStyle.M3Expressive) 16.dp else 0.dp,
                    top = if (style == MaterialDesignStyle.M3Expressive) 6.dp else 0.dp,
                    bottom = if (hasBottomFabClearance) 92.dp else if (style == MaterialDesignStyle.M3Expressive) 12.dp else 0.dp
                ),
                verticalArrangement = Arrangement.spacedBy(if (style == MaterialDesignStyle.M3Expressive) 3.dp else 0.dp)
            ) {
                itemsIndexed(items, key = { _, it -> "${it.accountId}:${it.folderId}:${it.uid}" }) { index, msg ->
                    val unread = (msg.flags and MailFlags.SEEN) == 0
                    val flagged = (msg.flags and MailFlags.FLAGGED) != 0
                    val selected = state.activeMessage?.summary?.let {
                        it.accountId == msg.accountId && it.folderId == msg.folderId && it.uid == msg.uid
                    } ?: false

                    when (style) {
                        MaterialDesignStyle.M3Expressive -> {
                            ExpressiveMessageCard(
                                msg = msg,
                                index = index,
                                totalCount = items.size,
                                unread = unread,
                                flagged = flagged,
                                selected = selected,
                                accountBadge = if (showAccountBadge) state.emailForAccount(msg.accountId) else null,
                                onClick = { state.openMessage(msg) }
                            )
                        }
                        MaterialDesignStyle.M2Classic -> {
                            M2MessageRow(
                                msg = msg,
                                unread = unread,
                                flagged = flagged,
                                selected = selected,
                                accountBadge = if (showAccountBadge) state.emailForAccount(msg.accountId) else null,
                                onClick = { state.openMessage(msg) }
                            )
                            HorizontalDivider(
                                color = MaterialTheme.colorScheme.outlineVariant,
                                modifier = Modifier.padding(start = 68.dp)
                            )
                        }
                        MaterialDesignStyle.M3Baseline -> {
                            M3BaselineMessageRow(
                                msg = msg,
                                unread = unread,
                                flagged = flagged,
                                selected = selected,
                                accountBadge = if (showAccountBadge) state.emailForAccount(msg.accountId) else null,
                                onClick = { state.openMessage(msg) }
                            )
                            HorizontalDivider(
                                color = MaterialTheme.colorScheme.outlineVariant,
                                modifier = Modifier.padding(horizontal = 14.dp)
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun ExpressiveMessageCard(
    msg: MessageSummary,
    index: Int,
    totalCount: Int,
    unread: Boolean,
    flagged: Boolean,
    selected: Boolean,
    accountBadge: String?,
    onClick: () -> Unit
) {
    val shape = expressiveStackedItemShape(index, totalCount, outerCorner = 28.dp, innerCorner = 8.dp)
    val bg by animateColorAsState(
        targetValue = when {
            selected -> MaterialTheme.colorScheme.primaryContainer
            unread -> MaterialTheme.colorScheme.surfaceContainerHigh
            else -> MaterialTheme.colorScheme.surfaceContainerLow
        },
        animationSpec = MaterialMotion.expressiveFastEffects(),
        label = "m3eCardBg"
    )

    Surface(
        color = bg,
        shape = shape,
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 74.dp)
            .clip(shape)
            .clickable(onClick = onClick)
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp)
        ) {
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier
                    .size(40.dp)
                    .clip(CircleShape)
                    .background(
                        if (selected || unread) MaterialTheme.colorScheme.primary
                        else MaterialTheme.colorScheme.primaryContainer
                    )
            ) {
                Text(
                    initialsFor(msg.fromName.ifEmpty { msg.fromEmail }),
                    style = MaterialTheme.typography.titleSmall,
                    color = if (selected || unread) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onPrimaryContainer,
                    fontWeight = FontWeight.Bold
                )
            }
            Spacer(Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        msg.fromName.ifEmpty { msg.fromEmail },
                        style = MaterialTheme.typography.titleSmall,
                        fontWeight = if (unread) FontWeight.ExtraBold else FontWeight.SemiBold,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f)
                    )
                    if (msg.hasAttachments) {
                        Icon(Icons.Default.AttachFile, contentDescription = null, modifier = Modifier.size(14.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                        Spacer(Modifier.width(4.dp))
                    }
                    if (flagged) {
                        Icon(Icons.Default.Star, contentDescription = null, modifier = Modifier.size(16.dp), tint = Color(0xFFE5A50A))
                        Spacer(Modifier.width(4.dp))
                    }
                    Text(
                        PlatformServices.formatEpochShort(msg.dateMs),
                        style = MaterialTheme.typography.labelSmall,
                        fontWeight = if (unread) FontWeight.Bold else FontWeight.Normal,
                        color = if (unread) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
                Spacer(Modifier.height(2.dp))
                Text(
                    msg.subject.ifEmpty { "(No Subject)" },
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = if (unread) FontWeight.Bold else FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                if (msg.snippet.isNotEmpty()) {
                    Spacer(Modifier.height(2.dp))
                    Text(
                        msg.snippet,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis
                    )
                }
                if (accountBadge != null) {
                    Spacer(Modifier.height(3.dp))
                    Text(accountBadge, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
                }
            }
        }
    }
}

@Composable
private fun M2MessageRow(
    msg: MessageSummary,
    unread: Boolean,
    flagged: Boolean,
    selected: Boolean,
    accountBadge: String?,
    onClick: () -> Unit
) {
    val bg by animateColorAsState(
        targetValue = if (selected) MaterialTheme.colorScheme.primaryContainer.copy(alpha = 0.65f) else Color.Transparent,
        animationSpec = MaterialMotion.m2Standard(160),
        label = "m2RowBg"
    )
    Row(
        verticalAlignment = Alignment.Top,
        modifier = Modifier
            .fillMaxWidth()
            .background(bg)
            .clickable(onClick = onClick)
            .padding(horizontal = 16.dp, vertical = 12.dp)
    ) {
        // Classic Gmail M2 circular monogram avatar (40dp)
        Box(
            contentAlignment = Alignment.Center,
            modifier = Modifier
                .size(40.dp)
                .clip(CircleShape)
                .background(if (unread) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surfaceVariant)
        ) {
            Text(
                initialsFor(msg.fromName.ifEmpty { msg.fromEmail }),
                style = MaterialTheme.typography.titleMedium,
                color = if (unread) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        Spacer(Modifier.width(14.dp))
        Column(modifier = Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    msg.fromName.ifEmpty { msg.fromEmail },
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = if (unread) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f)
                )
                if (msg.hasAttachments) {
                    Icon(Icons.Default.AttachFile, contentDescription = null, modifier = Modifier.size(14.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                    Spacer(Modifier.width(4.dp))
                }
                Text(
                    PlatformServices.formatEpochShort(msg.dateMs),
                    style = MaterialTheme.typography.labelSmall,
                    fontWeight = if (unread) FontWeight.Bold else FontWeight.Normal,
                    color = if (unread) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onSurfaceVariant
                )
            }
            Spacer(Modifier.height(2.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    msg.subject.ifEmpty { "(No Subject)" },
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = if (unread) FontWeight.Bold else FontWeight.Normal,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f)
                )
                if (flagged) {
                    Icon(Icons.Default.Star, contentDescription = null, modifier = Modifier.size(16.dp), tint = Color(0xFFF9AB00))
                }
            }
            if (msg.snippet.isNotEmpty()) {
                Spacer(Modifier.height(2.dp))
                Text(
                    msg.snippet,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
            if (accountBadge != null) {
                Spacer(Modifier.height(2.dp))
                Text(accountBadge, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
            }
        }
    }
}

@Composable
private fun M3BaselineMessageRow(
    msg: MessageSummary,
    unread: Boolean,
    flagged: Boolean,
    selected: Boolean,
    accountBadge: String?,
    onClick: () -> Unit
) {
    val bg = if (selected) MaterialTheme.colorScheme.secondaryContainer.copy(alpha = 0.55f) else Color.Transparent
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(bg)
            .clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 10.dp)
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            if (unread) {
                Box(modifier = Modifier.size(8.dp).clip(CircleShape).background(MaterialTheme.colorScheme.primary))
                Spacer(Modifier.width(6.dp))
            }
            Text(
                msg.fromName.ifEmpty { msg.fromEmail },
                style = MaterialTheme.typography.titleSmall,
                fontWeight = if (unread) FontWeight.Bold else FontWeight.Medium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f)
            )
            if (msg.hasAttachments) {
                Icon(Icons.Default.AttachFile, contentDescription = null, modifier = Modifier.size(14.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.width(4.dp))
            }
            if (flagged) {
                Icon(Icons.Default.Star, contentDescription = null, modifier = Modifier.size(15.dp), tint = Color(0xFFE5A50A))
                Spacer(Modifier.width(4.dp))
            }
            Text(
                PlatformServices.formatEpochShort(msg.dateMs),
                style = MaterialTheme.typography.labelSmall,
                color = if (unread) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant
            )
        }
        Spacer(Modifier.height(2.dp))
        Text(
            msg.subject.ifEmpty { "(No Subject)" },
            style = MaterialTheme.typography.bodyMedium,
            fontWeight = if (unread) FontWeight.SemiBold else FontWeight.Normal,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
        if (msg.snippet.isNotEmpty()) {
            Spacer(Modifier.height(2.dp))
            Text(
                msg.snippet,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
        if (accountBadge != null) {
            Spacer(Modifier.height(3.dp))
            Text(accountBadge, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.primary)
        }
    }
}

@Composable
private fun DetailOrComposePane(
    state: BurnMailState,
    showBackButton: Boolean,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    AnimatedContent(
        targetState = state.composeOpen,
        modifier = modifier,
        transitionSpec = {
            val spatialOffset = if (style == MaterialDesignStyle.M3Expressive)
                MaterialMotion.expressiveDefaultSpatial<IntOffset>()
            else MaterialMotion.m2Standard<IntOffset>(220)
            val spatialScale = if (style == MaterialDesignStyle.M3Expressive)
                MaterialMotion.expressiveDefaultSpatial<Float>()
            else MaterialMotion.m2Standard<Float>(220)
            val fadeSpec = if (style == MaterialDesignStyle.M3Expressive)
                MaterialMotion.expressiveFastEffects<Float>()
            else tween<Float>(170)

            if (targetState) {
                (slideInVertically(animationSpec = spatialOffset) { it / 6 } +
                    scaleIn(initialScale = 0.94f, animationSpec = spatialScale) +
                    fadeIn(animationSpec = fadeSpec)) togetherWith
                    (scaleOut(targetScale = 0.97f, animationSpec = spatialScale) +
                        fadeOut(animationSpec = fadeSpec))
            } else {
                (scaleIn(initialScale = 0.97f, animationSpec = spatialScale) +
                    fadeIn(animationSpec = fadeSpec)) togetherWith
                    (slideOutVertically(animationSpec = spatialOffset) { it / 6 } +
                        scaleOut(targetScale = 0.94f, animationSpec = spatialScale) +
                        fadeOut(animationSpec = fadeSpec))
            }
        },
        label = "detailOrComposeTransition"
    ) { isCompose ->
        if (isCompose) {
            ComposePane(state = state, showBackButton = showBackButton, modifier = Modifier.fillMaxSize())
        } else {
            ReadingPane(state = state, showBackButton = showBackButton, modifier = Modifier.fillMaxSize())
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ReadingPane(
    state: BurnMailState,
    showBackButton: Boolean,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val detail = state.activeMessage
    val paneBg = if (style == MaterialDesignStyle.M2Classic) {
        if (isDark) Color(0xFF121212) else Color(0xFFFAFAFA)
    } else {
        MaterialTheme.colorScheme.surface
    }

    Box(modifier = modifier.background(paneBg)) {
        Column(modifier = Modifier.fillMaxSize()) {
            // Top App Bar:
            // - MD2: Elevated 4dp solid bar with crisp shadow & actions inside TopAppBar
            // - MD3 Expressive: Clean minimal top bar (actions live in the signature bottom Floating Toolbar!)
            // - MD3 Baseline: Standard TopAppBar with actions
            if (style == MaterialDesignStyle.M2Classic) {
                M2ElevatedSurface(
                    elevation = 4.dp,
                    shape = RoundedCornerShape(0.dp),
                    modifier = Modifier.fillMaxWidth().height(56.dp)
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxSize().padding(horizontal = 8.dp)
                    ) {
                        if (showBackButton) {
                            IconButton(onClick = { state.compactPane = CompactPane.List }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                            }
                        } else {
                            Spacer(Modifier.width(8.dp))
                        }
                        Text(
                            detail?.summary?.subject?.ifEmpty { "(No Subject)" } ?: "BurnMail",
                            style = MaterialTheme.typography.titleLarge,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f)
                        )
                        if (detail != null) {
                            val seen = (detail.summary.flags and MailFlags.SEEN) != 0
                            val flagged = (detail.summary.flags and MailFlags.FLAGGED) != 0
                            IconButton(onClick = { state.inlineReplyOpen = !state.inlineReplyOpen }) {
                                Icon(Icons.AutoMirrored.Filled.Reply, contentDescription = "Reply")
                            }
                            IconButton(onClick = { state.toggleFlag(detail.summary, MailFlags.SEEN) }) {
                                Icon(
                                    if (seen) Icons.Default.MarkEmailUnread else Icons.Default.MarkEmailRead,
                                    contentDescription = if (seen) "Mark Unread" else "Mark Read"
                                )
                            }
                            IconButton(onClick = { state.toggleFlag(detail.summary, MailFlags.FLAGGED) }) {
                                Icon(
                                    if (flagged) Icons.Default.Star else Icons.Default.StarOutline,
                                    contentDescription = if (flagged) "Unflag" else "Flag",
                                    tint = if (flagged) Color(0xFFF9AB00) else LocalContentColor.current
                                )
                            }
                        }
                    }
                }
            } else {
                TopAppBar(
                    colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
                    title = {
                        Text(
                            if (style == MaterialDesignStyle.M3Expressive) "Message"
                            else detail?.summary?.subject?.ifEmpty { "(No Subject)" } ?: "BurnMail",
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            style = if (style == MaterialDesignStyle.M3Expressive)
                                MaterialTheme.typography.titleLarge
                            else MaterialTheme.typography.titleMedium
                        )
                    },
                    navigationIcon = {
                        if (showBackButton) {
                            IconButton(onClick = { state.compactPane = CompactPane.List }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                            }
                        }
                    },
                    actions = {
                        if (detail != null && style == MaterialDesignStyle.M3Expressive) {
                            val flagged = (detail.summary.flags and MailFlags.FLAGGED) != 0
                            IconButton(onClick = { state.toggleFlag(detail.summary, MailFlags.FLAGGED) }) {
                                Icon(
                                    if (flagged) Icons.Default.Star else Icons.Default.StarOutline,
                                    contentDescription = if (flagged) "Unstar" else "Star",
                                    tint = if (flagged) Color(0xFFE5A50A) else MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                        } else if (detail != null && style == MaterialDesignStyle.M3Baseline) {
                            val seen = (detail.summary.flags and MailFlags.SEEN) != 0
                            val flagged = (detail.summary.flags and MailFlags.FLAGGED) != 0
                            IconButton(onClick = { state.inlineReplyOpen = !state.inlineReplyOpen }) {
                                Icon(Icons.AutoMirrored.Filled.Reply, contentDescription = "Reply")
                            }
                            IconButton(onClick = { state.toggleFlag(detail.summary, MailFlags.SEEN) }) {
                                Icon(if (seen) Icons.Default.MarkEmailUnread else Icons.Default.MarkEmailRead, contentDescription = "Toggle Read")
                            }
                            IconButton(onClick = { state.toggleFlag(detail.summary, MailFlags.FLAGGED) }) {
                                Icon(
                                    if (flagged) Icons.Default.Star else Icons.Default.StarOutline,
                                    contentDescription = "Toggle Flag",
                                    tint = if (flagged) Color(0xFFE5A50A) else LocalContentColor.current
                                )
                            }
                        }
                    }
                )
            }

            if (detail == null) {
                Box(contentAlignment = Alignment.Center, modifier = Modifier.fillMaxSize().padding(32.dp)) {
                    Column(horizontalAlignment = Alignment.CenterHorizontally) {
                        if (style == MaterialDesignStyle.M3Expressive) {
                            Box(
                                contentAlignment = Alignment.Center,
                                modifier = Modifier
                                    .size(96.dp)
                                    .clip(ScallopedCookieShape(lobes = 12, depth = 0.085f))
                                    .background(MaterialTheme.colorScheme.primaryContainer)
                            ) {
                                Icon(
                                    Icons.Default.MailOutline,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.primary,
                                    modifier = Modifier.size(42.dp)
                                )
                            }
                        } else {
                            Icon(
                                Icons.Default.MailOutline,
                                contentDescription = null,
                                tint = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.size(56.dp)
                            )
                        }
                        Spacer(Modifier.height(14.dp))
                        Text(
                            "Select a message to read",
                            style = if (style == MaterialDesignStyle.M3Expressive)
                                MaterialTheme.typography.headlineSmall
                            else MaterialTheme.typography.titleLarge
                        )
                        Spacer(Modifier.height(6.dp))
                        Text(
                            "${style.displayName}  ·  burnmail_core ${state.bridge.version()}",
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant
                        )
                    }
                }
                return@Column
            }

            if (style == MaterialDesignStyle.M3Expressive) {
                Text(
                    detail.summary.subject.ifEmpty { "(No Subject)" },
                    style = MaterialTheme.typography.titleLarge.copy(fontSize = 20.sp, lineHeight = 26.sp),
                    fontWeight = FontWeight.Bold,
                    maxLines = 3,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp)
                )
            }

            if (state.loadingMessage) {
                if (style == MaterialDesignStyle.M3Expressive) {
                    ExpressiveWavyLinearProgressIndicator(
                        progress = null,
                        modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 4.dp)
                    )
                } else {
                    LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                }
            }

            // Sender Header Card (M2 4dp elevated card vs M3 Expressive 20dp tonal card)
            val headerShape = when (style) {
                MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
                MaterialDesignStyle.M3Expressive -> RoundedCornerShape(20.dp)
                MaterialDesignStyle.M3Baseline -> RoundedCornerShape(14.dp)
            }
            val headerContent: @Composable () -> Unit = {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.padding(14.dp)
                ) {
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(40.dp)
                            .clip(CircleShape)
                            .background(MaterialTheme.colorScheme.primaryContainer)
                    ) {
                        Text(
                            initialsFor(detail.summary.fromName.ifEmpty { detail.summary.fromEmail }),
                            style = MaterialTheme.typography.titleMedium,
                            color = MaterialTheme.colorScheme.onPrimaryContainer,
                            fontWeight = FontWeight.Bold
                        )
                    }
                    Spacer(Modifier.width(12.dp))
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            detail.summary.fromName.ifEmpty { detail.summary.fromEmail },
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.Bold,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        Text(
                            detail.summary.fromEmail,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                    Text(
                        PlatformServices.formatEpochFull(detail.summary.dateMs),
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                }
            }

            if (style == MaterialDesignStyle.M2Classic) {
                M2ElevatedSurface(
                    elevation = 1.dp,
                    shape = headerShape,
                    border = BorderStroke(0.5.dp, MaterialTheme.colorScheme.outlineVariant),
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 8.dp),
                    content = headerContent
                )
            } else {
                Surface(
                    color = MaterialTheme.colorScheme.surfaceContainerLow,
                    shape = headerShape,
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 6.dp),
                    content = headerContent
                )
            }

            // Received attachments strip (click chip to download & save)
            val visibleAtts = remember(detail) { detail.visibleAttachments() }
            if (visibleAtts.isNotEmpty()) {
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .horizontalScroll(rememberScrollState())
                        .padding(horizontal = 14.dp, vertical = 4.dp)
                ) {
                    for (att in visibleAtts) {
                        AssistChip(
                            onClick = { state.downloadAndSaveAttachment(att) },
                            shape = when (style) {
                                MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
                                MaterialDesignStyle.M3Expressive -> CircleShape
                                MaterialDesignStyle.M3Baseline -> RoundedCornerShape(8.dp)
                            },
                            leadingIcon = {
                                Icon(Icons.Default.Download, contentDescription = null, modifier = Modifier.size(16.dp))
                            },
                            label = {
                                Text(
                                    "${att.filename.ifEmpty { "attachment" }} (${formatByteSize(att.sizeBytes)})",
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                            }
                        )
                    }
                }
            }

            // Collapsible Inline Quick Reply Card (Expressive spring vs M2 FastOutSlowIn)
            AnimatedVisibility(
                visible = state.inlineReplyOpen,
                enter = if (style == MaterialDesignStyle.M3Expressive) {
                    expandVertically(MaterialMotion.expressiveDefaultSpatial()) + fadeIn(MaterialMotion.expressiveFastEffects())
                } else {
                    expandVertically(MaterialMotion.m2Standard()) + fadeIn(MaterialMotion.m2Standard(150))
                },
                exit = if (style == MaterialDesignStyle.M3Expressive) {
                    shrinkVertically(MaterialMotion.expressiveDefaultSpatial()) + fadeOut(MaterialMotion.expressiveFastEffects())
                } else {
                    shrinkVertically(MaterialMotion.m2Standard()) + fadeOut(MaterialMotion.m2Standard(150))
                }
            ) {
                Surface(
                    color = if (style == MaterialDesignStyle.M2Classic) {
                        if (isDark) m2DarkSurfaceColor(2.dp) else Color.White
                    } else MaterialTheme.colorScheme.surfaceContainer,
                    shadowElevation = if (style == MaterialDesignStyle.M2Classic) 2.dp else 0.dp,
                    shape = headerShape,
                    modifier = Modifier.fillMaxWidth().padding(horizontal = 14.dp, vertical = 6.dp)
                ) {
                    Column(modifier = Modifier.padding(12.dp)) {
                        OutlinedTextField(
                            value = state.inlineReplyBody,
                            onValueChange = { state.inlineReplyBody = it },
                            placeholder = { Text("Write a quick reply in Markdown...") },
                            minLines = 3,
                            maxLines = 6,
                            shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(16.dp),
                            modifier = Modifier.fillMaxWidth()
                        )
                        Spacer(Modifier.height(8.dp))
                        Row(horizontalArrangement = Arrangement.End, modifier = Modifier.fillMaxWidth()) {
                            if (style == MaterialDesignStyle.M2Classic) {
                                M2OutlinedButton(text = "Cancel", onClick = { state.inlineReplyOpen = false })
                                Spacer(Modifier.width(8.dp))
                                M2ContainedButton(
                                    text = if (state.sending) "Sending..." else "Send Reply",
                                    enabled = !state.sending && state.inlineReplyBody.isNotBlank(),
                                    onClick = { state.sendInlineReply() }
                                )
                            } else {
                                TextButton(onClick = { state.inlineReplyOpen = false }) { Text("Cancel") }
                                Spacer(Modifier.width(8.dp))
                                Button(
                                    onClick = { state.sendInlineReply() },
                                    enabled = !state.sending && state.inlineReplyBody.isNotBlank(),
                                    shape = CircleShape
                                ) {
                                    Text(if (state.sending) "Sending..." else "Send Reply")
                                }
                            }
                        }
                    }
                }
            }

            // Email body surface (litehtml -> Compose Canvas)
            val isPlain = detail.bodyHtml.isBlank()
            val htmlToRender = remember(detail) {
                if (isPlain) {
                    "<html><body style='background:#ffffff;color:#1b1d22;font-family:sans-serif;font-size:15px;line-height:1.6;margin:0'>" +
                        escapeHtml(detail.bodyPlain.ifEmpty { "(Empty message)" }) +
                        "</body></html>"
                } else {
                    detail.bodyHtml
                }
            }

            val bodyShape = when (style) {
                MaterialDesignStyle.M2Classic -> RoundedCornerShape(4.dp)
                MaterialDesignStyle.M3Expressive -> RoundedCornerShape(20.dp)
                MaterialDesignStyle.M3Baseline -> RoundedCornerShape(14.dp)
            }
            val bottomSpace = if (style == MaterialDesignStyle.M3Expressive) 92.dp else 10.dp

            Surface(
                color = if (style == MaterialDesignStyle.M3Expressive) MaterialTheme.colorScheme.surfaceContainerLow else MaterialTheme.colorScheme.surface,
                shape = bodyShape,
                shadowElevation = if (style == MaterialDesignStyle.M2Classic) 1.dp else 0.dp,
                tonalElevation = if (style == MaterialDesignStyle.M2Classic) 0.dp else 1.dp,
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f)
                    .padding(start = 14.dp, end = 14.dp, top = 6.dp, bottom = bottomSpace)
                    .border(1.dp, MaterialTheme.colorScheme.outlineVariant, bodyShape)
                    .clip(bodyShape)
            ) {
                HtmlEmailCanvas(
                    bridge = state.bridge,
                    html = htmlToRender,
                    inlineAssets = state.activeInlineAssets,
                    directProxy = state.accounts.firstOrNull { it.accountId == detail.summary.accountId }?.directProxy ?: false,
                    darkSurface = false,
                    onLinkClick = { url -> PlatformServices.openBrowserUrl(url) },
                    modifier = Modifier.fillMaxSize()
                )
            }
        }

        // Signature M3 Expressive Vibrant Floating Toolbar hovering centered above bottom of Reading Pane
        if (style == MaterialDesignStyle.M3Expressive && detail != null) {
            val seen = (detail.summary.flags and MailFlags.SEEN) != 0
            val flagged = (detail.summary.flags and MailFlags.FLAGGED) != 0
            ExpressiveFloatingToolbar(
                seen = seen,
                flagged = flagged,
                onReply = { state.inlineReplyOpen = !state.inlineReplyOpen },
                onForward = { state.forwardMessage(detail) },
                onToggleRead = { state.toggleFlag(detail.summary, MailFlags.SEEN) },
                onToggleFlag = { state.toggleFlag(detail.summary, MailFlags.FLAGGED) },
                onCompose = { state.openCompose() },
                showComposeFab = !showBackButton,
                modifier = Modifier
                    .align(Alignment.BottomCenter)
                    .padding(bottom = 16.dp)
            )
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ComposePane(
    state: BurnMailState,
    showBackButton: Boolean,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val fieldShape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(16.dp)
    var bodyFieldValue by remember(state.composeOpen) {
        mutableStateOf(TextFieldValue(state.composeBody, TextRange(state.composeBody.length)))
    }
    val undoStack = remember(state.composeOpen) { mutableStateListOf<TextFieldValue>() }
    var extraSnippetsOpen by remember(state.composeOpen) { mutableStateOf(false) }
    var fromMenuExpanded by remember(state.composeOpen) { mutableStateOf(false) }
    LaunchedEffect(state.composeBody) {
        if (bodyFieldValue.text != state.composeBody) {
            bodyFieldValue = TextFieldValue(state.composeBody, TextRange(state.composeBody.length))
        }
    }

    fun applyQuickSnippet(snippet: FormatSnippet) {
        if (undoStack.size >= 40) undoStack.removeAt(0)
        undoStack.add(bodyFieldValue)
        val next = applyFormatSnippet(bodyFieldValue, snippet)
        bodyFieldValue = next
        state.composeBody = next.text
    }

    BoxWithConstraints(modifier = modifier.background(MaterialTheme.colorScheme.surface)) {
        val narrowCompose = maxWidth < 460.dp
        Column(modifier = Modifier.fillMaxSize()) {
            if (style == MaterialDesignStyle.M3Expressive) {
                TopAppBar(
                    colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
                    title = {
                        Text(
                            "Compose",
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            style = MaterialTheme.typography.headlineSmall
                        )
                    },
                    navigationIcon = {
                        IconButton(onClick = { state.closeCompose() }) {
                            Icon(Icons.Default.Close, contentDescription = "Close")
                        }
                    },
                    actions = {
                        if (state.activeDraftId.isNotEmpty() || state.composeBody.isNotBlank()) {
                            IconButton(onClick = {
                                if (state.activeDraftId.isNotEmpty()) state.deleteLocalDraft(state.activeDraftId)
                                state.closeCompose()
                            }) {
                                Icon(Icons.Default.DeleteOutline, contentDescription = "Discard")
                            }
                        }
                        IconButton(onClick = {
                            state.composePreview = !state.composePreview
                            if (state.composePreview) state.refreshComposePreview(isDark)
                        }) {
                            Icon(
                                if (state.composePreview) Icons.Default.Edit else Icons.Default.Visibility,
                                contentDescription = if (state.composePreview) "Back to Editor" else "Preview HTML"
                            )
                        }
                    }
                )

                Column(
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(horizontal = 16.dp, vertical = 4.dp)
                ) {
                    // Outlined ExposedDropdownMenuBox From-account selector
                    val currentFromLabel = if (state.accounts.isEmpty()) {
                        "No account connected"
                    } else {
                        val acc = state.accounts[state.composeFromIndex.coerceIn(0, state.accounts.lastIndex)]
                        if (acc.displayName.isNotBlank() && acc.displayName != acc.email) {
                            "${acc.email} (${acc.displayName})"
                        } else acc.email
                    }
                    ExposedDropdownMenuBox(
                        expanded = fromMenuExpanded,
                        onExpandedChange = {
                            if (state.accounts.isNotEmpty()) fromMenuExpanded = !fromMenuExpanded
                        }
                    ) {
                        OutlinedTextField(
                            value = currentFromLabel,
                            onValueChange = {},
                            readOnly = true,
                            label = { Text("From") },
                            leadingIcon = { Icon(Icons.Default.AlternateEmail, contentDescription = null) },
                            trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = fromMenuExpanded) },
                            singleLine = true,
                            shape = RoundedCornerShape(16.dp),
                            modifier = Modifier
                                .fillMaxWidth()
                                .menuAnchor(MenuAnchorType.PrimaryNotEditable)
                        )
                        ExposedDropdownMenu(
                            expanded = fromMenuExpanded,
                            onDismissRequest = { fromMenuExpanded = false },
                            shape = RoundedCornerShape(18.dp)
                        ) {
                            state.accounts.forEachIndexed { idx, acc ->
                                DropdownMenuItem(
                                    text = { Text(acc.email, fontWeight = if (idx == state.composeFromIndex) FontWeight.Bold else FontWeight.Normal) },
                                    onClick = {
                                        state.composeFromIndex = idx
                                        fromMenuExpanded = false
                                    }
                                )
                            }
                        }
                    }

                    OutlinedTextField(
                        value = state.composeTo,
                        onValueChange = { state.composeTo = it },
                        label = { Text("To") },
                        placeholder = { Text("recipient@example.com") },
                        leadingIcon = { Icon(Icons.Default.PersonAdd, contentDescription = null) },
                        singleLine = true,
                        shape = RoundedCornerShape(16.dp),
                        modifier = Modifier.fillMaxWidth()
                    )
                    OutlinedTextField(
                        value = state.composeSubject,
                        onValueChange = { state.composeSubject = it },
                        label = { Text("Subject") },
                        leadingIcon = { Icon(Icons.AutoMirrored.Filled.Subject, contentDescription = null) },
                        singleLine = true,
                        shape = RoundedCornerShape(16.dp),
                        modifier = Modifier.fillMaxWidth()
                    )

                    // Centered M3E Connected Format Chip Group (Markdown | Typst | Plain)
                    ExpressiveConnectedChipGroup(
                        options = listOf("Markdown", "Typst", "Plain"),
                        selectedIndex = state.composeFormat.ordinal,
                        onSelect = { idx ->
                            state.composeFormat = ComposeFormat.entries[idx]
                            if (state.composePreview) state.refreshComposePreview(isDark)
                        },
                        modifier = Modifier.fillMaxWidth()
                    )

                    if (state.composeAttachments.isNotEmpty()) {
                        Row(
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
                        ) {
                            state.composeAttachments.forEachIndexed { idx, att ->
                                InputChip(
                                    selected = true,
                                    onClick = { state.removeComposeAttachment(idx) },
                                    shape = CircleShape,
                                    label = { Text("${att.filename} (${formatByteSize(att.bytes.size.toLong())})") },
                                    trailingIcon = {
                                        Icon(Icons.Default.Close, contentDescription = "Remove", modifier = Modifier.size(16.dp))
                                    }
                                )
                            }
                        }
                    }

                    if (state.composePreview) {
                        val pShape = RoundedCornerShape(20.dp)
                        Surface(
                            color = MaterialTheme.colorScheme.surfaceContainerLow,
                            shape = pShape,
                            modifier = Modifier
                                .fillMaxWidth()
                                .weight(1f)
                                .border(1.dp, MaterialTheme.colorScheme.outlineVariant, pShape)
                                .clip(pShape)
                        ) {
                            HtmlEmailCanvas(
                                bridge = state.bridge,
                                html = state.composePreviewHtml,
                                inlineAssets = state.composePreviewAssets,
                                directProxy = false,
                                darkSurface = isDark && state.composeFormat != ComposeFormat.Plain,
                                onLinkClick = { url -> PlatformServices.openBrowserUrl(url) },
                                modifier = Modifier.fillMaxSize()
                            )
                        }
                    } else {
                        OutlinedTextField(
                            value = bodyFieldValue,
                            onValueChange = { next ->
                                if (next.text != bodyFieldValue.text) {
                                    if (undoStack.size >= 40) undoStack.removeAt(0)
                                    undoStack.add(bodyFieldValue)
                                }
                                bodyFieldValue = next
                                state.composeBody = next.text
                            },
                            placeholder = {
                                Text(
                                    when (state.composeFormat) {
                                        ComposeFormat.Typst -> "Write in Typst (= Heading, $ e^(i pi) + 1 = 0 $)..."
                                        ComposeFormat.Markdown -> "Write in Markdown with LaTeX math..."
                                        ComposeFormat.Plain -> "Write plain text message..."
                                    }
                                )
                            },
                            shape = RoundedCornerShape(20.dp),
                            colors = OutlinedTextFieldDefaults.colors(
                                unfocusedContainerColor = MaterialTheme.colorScheme.surfaceContainerLow,
                                focusedContainerColor = MaterialTheme.colorScheme.surfaceContainerLow,
                                unfocusedBorderColor = MaterialTheme.colorScheme.outlineVariant,
                                focusedBorderColor = MaterialTheme.colorScheme.primary
                            ),
                            modifier = Modifier.fillMaxWidth().weight(1f)
                        )

                        AnimatedVisibility(visible = extraSnippetsOpen && state.composeFormat != ComposeFormat.Plain) {
                            ComposeKeyboardToolbar(
                                format = state.composeFormat,
                                canUndo = undoStack.isNotEmpty(),
                                onUndo = {
                                    if (undoStack.isNotEmpty()) {
                                        val prev = undoStack.removeAt(undoStack.lastIndex)
                                        bodyFieldValue = prev
                                        state.composeBody = prev.text
                                    }
                                },
                                onSnippet = { snippet -> applyQuickSnippet(snippet) }
                            )
                        }

                        // Centered M3E Floating Formatting Toolbar Pill
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            val isTypst = state.composeFormat == ComposeFormat.Typst
                            ExpressiveComposeFormattingToolbar(
                                attachmentCount = state.composeAttachments.size,
                                extraSnippetsExpanded = extraSnippetsOpen,
                                showSnippetsToggle = state.composeFormat != ComposeFormat.Plain,
                                onBold = {
                                    applyQuickSnippet(
                                        if (isTypst) FormatSnippet("*B*", "*", "*", kind = SnippetKind.Wrap)
                                        else FormatSnippet("**B**", "**", "**", kind = SnippetKind.Wrap)
                                    )
                                },
                                onCode = {
                                    applyQuickSnippet(FormatSnippet("` `", "`", "`", kind = SnippetKind.Wrap))
                                },
                                onFormula = {
                                    applyQuickSnippet(
                                        if (isTypst) FormatSnippet("$ $", "$ ", " $", kind = SnippetKind.Wrap)
                                        else FormatSnippet("$ $", "$", "$", kind = SnippetKind.Wrap)
                                    )
                                },
                                onHeading = {
                                    applyQuickSnippet(
                                        if (isTypst) FormatSnippet("=", "= ", kind = SnippetKind.LinePrefix)
                                        else FormatSnippet("#", "# ", kind = SnippetKind.LinePrefix)
                                    )
                                },
                                onAttach = { state.pickComposeAttachments() },
                                onToggleExtraSnippets = { extraSnippetsOpen = !extraSnippetsOpen }
                            )
                        }
                    }

                    // Bottom 54dp Connected 2-Button Group: Save Draft (tonal) + Send (filled)
                    ExpressiveConnectedActionPair(
                        leftLabel = if (state.savingDraft) "Saving..." else "Save Draft",
                        leftIcon = Icons.Default.Save,
                        leftFilled = false,
                        leftEnabled = !state.savingDraft,
                        onLeftClick = { state.saveCurrentDraft() },
                        rightLabel = if (state.sending) "Sending..." else "Send",
                        rightIcon = Icons.AutoMirrored.Filled.Send,
                        rightFilled = true,
                        rightEnabled = !state.sending,
                        onRightClick = { state.sendComposedMail() },
                        modifier = Modifier.padding(bottom = 8.dp)
                    )
                }
                return@Column
            }

            if (style == MaterialDesignStyle.M2Classic) {
                M2ElevatedSurface(
                    elevation = 4.dp,
                    shape = RoundedCornerShape(0.dp),
                    modifier = Modifier.fillMaxWidth().height(56.dp)
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(4.dp),
                        modifier = Modifier.fillMaxSize().padding(horizontal = 8.dp)
                    ) {
                        if (showBackButton) {
                            IconButton(onClick = { state.closeCompose() }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                            }
                        } else {
                            Spacer(Modifier.width(8.dp))
                        }
                        Text("Compose", style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                        if (narrowCompose) {
                            IconButton(onClick = { state.saveCurrentDraft() }, enabled = !state.savingDraft) {
                                Icon(Icons.Default.Save, contentDescription = "Save Draft")
                            }
                            IconButton(onClick = { state.pickComposeAttachments() }) {
                                Icon(Icons.Default.AttachFile, contentDescription = "Attach")
                            }
                            IconButton(onClick = {
                                if (state.activeDraftId.isNotEmpty()) state.deleteLocalDraft(state.activeDraftId)
                                state.closeCompose()
                            }) {
                                Icon(Icons.Default.DeleteOutline, contentDescription = "Discard")
                            }
                        } else {
                            M2OutlinedButton(
                                text = if (state.savingDraft) "Saving..." else "Save Draft",
                                onClick = { state.saveCurrentDraft() }
                            )
                            M2OutlinedButton(
                                text = if (state.composeAttachments.isEmpty()) "Attach" else "Attach (${state.composeAttachments.size})",
                                onClick = { state.pickComposeAttachments() }
                            )
                            M2OutlinedButton(text = "Discard", onClick = {
                                if (state.activeDraftId.isNotEmpty()) state.deleteLocalDraft(state.activeDraftId)
                                state.closeCompose()
                            })
                        }
                        M2ContainedButton(
                            text = if (state.sending) "Sending..." else "Send",
                            enabled = !state.sending,
                            onClick = { state.sendComposedMail() }
                        )
                    }
                }
            } else {
                TopAppBar(
                    colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
                    title = {
                        Text(
                            "New Mail",
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            style = if (style == MaterialDesignStyle.M3Expressive)
                                MaterialTheme.typography.headlineSmall
                            else MaterialTheme.typography.titleLarge
                        )
                    },
                    navigationIcon = {
                        if (showBackButton) {
                            IconButton(onClick = { state.closeCompose() }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                            }
                        }
                    },
                    actions = {
                        if (narrowCompose) {
                            IconButton(onClick = { state.saveCurrentDraft() }, enabled = !state.savingDraft) {
                                Icon(Icons.Default.Save, contentDescription = "Save Draft")
                            }
                            IconButton(onClick = { state.pickComposeAttachments() }) {
                                Icon(Icons.Default.AttachFile, contentDescription = "Attach")
                            }
                            IconButton(onClick = {
                                if (state.activeDraftId.isNotEmpty()) state.deleteLocalDraft(state.activeDraftId)
                                state.closeCompose()
                            }) {
                                Icon(Icons.Default.DeleteOutline, contentDescription = "Discard")
                            }
                        } else {
                            TextButton(onClick = { state.saveCurrentDraft() }, enabled = !state.savingDraft) {
                                Icon(Icons.Default.Save, contentDescription = null, modifier = Modifier.size(18.dp))
                                Spacer(Modifier.width(4.dp))
                                Text(if (state.savingDraft) "Saving..." else "Save Draft")
                            }
                            TextButton(onClick = { state.pickComposeAttachments() }) {
                                Icon(Icons.Default.AttachFile, contentDescription = null, modifier = Modifier.size(18.dp))
                                Spacer(Modifier.width(4.dp))
                                Text(
                                    if (state.composeAttachments.isEmpty()) "Attach"
                                    else "Attach (${state.composeAttachments.size})"
                                )
                            }
                            TextButton(onClick = {
                                if (state.activeDraftId.isNotEmpty()) state.deleteLocalDraft(state.activeDraftId)
                                state.closeCompose()
                            }) { Text("Discard") }
                        }
                        Spacer(Modifier.width(4.dp))
                        Button(
                            onClick = { state.sendComposedMail() },
                            enabled = !state.sending,
                            shape = CircleShape,
                            modifier = Modifier.padding(end = 10.dp)
                        ) {
                            Text(if (state.sending) "Sending..." else "Send")
                        }
                    }
                )
            }

            Column(
                verticalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxSize().padding(horizontal = 14.dp, vertical = 8.dp)
            ) {
                if (style == MaterialDesignStyle.M3Expressive) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
                    ) {
                        ExpressiveConnectedButtonGroup(
                            options = listOf("Write", "Preview"),
                            selectedIndex = if (state.composePreview) 1 else 0,
                            onSelect = { idx ->
                                state.composePreview = (idx == 1)
                                if (state.composePreview) state.refreshComposePreview(isDark)
                            },
                            modifier = Modifier.width(if (narrowCompose) 168.dp else 190.dp)
                        )
                        AssistChip(
                            onClick = {
                                val next = (state.composeFormat.ordinal + 1) % ComposeFormat.entries.size
                                state.composeFormat = ComposeFormat.entries[next]
                                if (state.composePreview) state.refreshComposePreview(isDark)
                            },
                            shape = CircleShape,
                            label = { Text("Format: ${state.composeFormat.name}") }
                        )
                        if (state.accounts.size > 1) {
                            AssistChip(
                                onClick = { state.composeFromIndex = (state.composeFromIndex + 1) % state.accounts.size },
                                shape = CircleShape,
                                label = {
                                    Text(
                                        state.accounts[state.composeFromIndex % state.accounts.size].email,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                            )
                        }
                    }
                } else {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
                    ) {
                        val chipShape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(8.dp)
                        AssistChip(
                            onClick = {
                                val next = (state.composeFormat.ordinal + 1) % ComposeFormat.entries.size
                                state.composeFormat = ComposeFormat.entries[next]
                                if (state.composePreview) state.refreshComposePreview(isDark)
                            },
                            shape = chipShape,
                            label = { Text("Format: ${state.composeFormat.name}") }
                        )
                        FilterChip(
                            selected = !state.composePreview,
                            onClick = { state.composePreview = false },
                            shape = chipShape,
                            label = { Text("Write") }
                        )
                        FilterChip(
                            selected = state.composePreview,
                            onClick = {
                                state.composePreview = true
                                state.refreshComposePreview(isDark)
                            },
                            shape = chipShape,
                            label = { Text("Preview") }
                        )
                        if (state.accounts.size > 1) {
                            AssistChip(
                                onClick = { state.composeFromIndex = (state.composeFromIndex + 1) % state.accounts.size },
                                shape = chipShape,
                                label = { Text("From: ${state.accounts[state.composeFromIndex % state.accounts.size].email}") }
                            )
                        }
                    }
                }

                OutlinedTextField(
                    value = state.composeTo,
                    onValueChange = { state.composeTo = it },
                    label = { Text("To") },
                    placeholder = { Text("recipient@example.com") },
                    singleLine = true,
                    shape = fieldShape,
                    modifier = Modifier.fillMaxWidth()
                )
                OutlinedTextField(
                    value = state.composeSubject,
                    onValueChange = { state.composeSubject = it },
                    label = { Text("Subject") },
                    singleLine = true,
                    shape = fieldShape,
                    modifier = Modifier.fillMaxWidth()
                )

                if (state.composeAttachments.isNotEmpty()) {
                    Row(
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
                    ) {
                        state.composeAttachments.forEachIndexed { idx, att ->
                            InputChip(
                                selected = true,
                                onClick = { state.removeComposeAttachment(idx) },
                                shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else CircleShape,
                                label = { Text("${att.filename} (${formatByteSize(att.bytes.size.toLong())})") },
                                trailingIcon = {
                                    Icon(Icons.Default.Close, contentDescription = "Remove", modifier = Modifier.size(16.dp))
                                }
                            )
                        }
                    }
                }

                if (state.composePreview) {
                    val pShape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(22.dp)
                    Surface(
                        shape = pShape,
                        modifier = Modifier
                            .fillMaxWidth()
                            .weight(1f)
                            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, pShape)
                            .clip(pShape)
                    ) {
                        HtmlEmailCanvas(
                            bridge = state.bridge,
                            html = state.composePreviewHtml,
                            inlineAssets = state.composePreviewAssets,
                            directProxy = false,
                            darkSurface = isDark && state.composeFormat != ComposeFormat.Plain,
                            onLinkClick = { url -> PlatformServices.openBrowserUrl(url) },
                            modifier = Modifier.fillMaxSize()
                        )
                    }
                } else {
                    OutlinedTextField(
                        value = bodyFieldValue,
                        onValueChange = { next ->
                            if (next.text != bodyFieldValue.text) {
                                if (undoStack.size >= 40) undoStack.removeAt(0)
                                undoStack.add(bodyFieldValue)
                            }
                            bodyFieldValue = next
                            state.composeBody = next.text
                        },
                        placeholder = { Text("Write in Markdown, LaTeX, or Typst...") },
                        shape = fieldShape,
                        modifier = Modifier.fillMaxWidth().weight(1f)
                    )
                    ComposeKeyboardToolbar(
                        format = state.composeFormat,
                        canUndo = undoStack.isNotEmpty(),
                        onUndo = {
                            if (undoStack.isNotEmpty()) {
                                val prev = undoStack.removeAt(undoStack.lastIndex)
                                bodyFieldValue = prev
                                state.composeBody = prev.text
                            }
                        },
                        onSnippet = { snippet ->
                            if (undoStack.size >= 40) undoStack.removeAt(0)
                            undoStack.add(bodyFieldValue)
                            val next = applyFormatSnippet(bodyFieldValue, snippet)
                            bodyFieldValue = next
                            state.composeBody = next.text
                        }
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun CompactDraftsPane(
    state: BurnMailState,
    showBackButton: Boolean,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    Column(modifier = modifier.background(MaterialTheme.colorScheme.surface)) {
        TopAppBar(
            colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
            title = {
                Text(
                    "Local Drafts",
                    style = if (style == MaterialDesignStyle.M3Expressive)
                        MaterialTheme.typography.headlineSmall
                    else MaterialTheme.typography.titleLarge
                )
            },
            navigationIcon = {
                if (showBackButton) {
                    IconButton(onClick = { state.compactPane = CompactPane.List }) {
                        Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                    }
                }
            },
            actions = {
                if (state.localDrafts.isNotEmpty()) {
                    IconButton(onClick = { state.clearAllLocalDrafts() }) {
                        Icon(Icons.Default.DeleteSweep, contentDescription = "Clear all drafts")
                    }
                }
            }
        )

        if (state.localDrafts.isEmpty()) {
            Box(
                contentAlignment = Alignment.Center,
                modifier = Modifier.weight(1f).fillMaxWidth().padding(28.dp)
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(80.dp)
                            .clip(ScallopedCookieShape(lobes = 9, depth = 0.095f))
                            .background(MaterialTheme.colorScheme.primaryContainer)
                    ) {
                        Icon(
                            Icons.Default.Drafts,
                            contentDescription = null,
                            tint = MaterialTheme.colorScheme.onPrimaryContainer,
                            modifier = Modifier.size(34.dp)
                        )
                    }
                    Spacer(Modifier.height(14.dp))
                    Text(
                        "No offline drafts saved",
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurface
                    )
                    Spacer(Modifier.height(6.dp))
                    Text(
                        "Markdown, Typst, and attachments are stored locally in SQLite.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant
                    )
                    Spacer(Modifier.height(16.dp))
                    FilledTonalButton(
                        onClick = { state.openCompose() },
                        shape = CircleShape
                    ) {
                        Icon(Icons.Default.Edit, contentDescription = null, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.width(8.dp))
                        Text("New Draft")
                    }
                }
            }
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f),
                contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 8.dp, bottom = 92.dp),
                verticalArrangement = Arrangement.spacedBy(3.dp)
            ) {
                itemsIndexed(state.localDrafts, key = { _, it -> it.draftId }) { index, draft ->
                    val shape = expressiveStackedItemShape(index, state.localDrafts.size)
                    val formatIcon = when (draft.format.lowercase()) {
                        "typst" -> Icons.Default.Functions
                        "markdown" -> Icons.Default.Description
                        else -> Icons.AutoMirrored.Filled.Notes
                    }
                    Surface(
                        color = MaterialTheme.colorScheme.surfaceContainerLow,
                        shape = shape,
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = 76.dp)
                            .clip(shape)
                            .clickable { state.openLocalDraft(draft.draftId) }
                    ) {
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            modifier = Modifier.padding(horizontal = 14.dp, vertical = 12.dp)
                        ) {
                            Box(
                                contentAlignment = Alignment.Center,
                                modifier = Modifier
                                    .size(40.dp)
                                    .clip(CircleShape)
                                    .background(MaterialTheme.colorScheme.primaryContainer)
                            ) {
                                Icon(
                                    formatIcon,
                                    contentDescription = null,
                                    tint = MaterialTheme.colorScheme.onPrimaryContainer,
                                    modifier = Modifier.size(20.dp)
                                )
                            }
                            Spacer(Modifier.width(12.dp))
                            Column(modifier = Modifier.weight(1f)) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    Text(
                                        draft.subject.ifBlank { "(Untitled Draft)" },
                                        style = MaterialTheme.typography.titleSmall,
                                        fontWeight = FontWeight.SemiBold,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis,
                                        modifier = Modifier.weight(1f)
                                    )
                                    Text(
                                        PlatformServices.formatEpochShort(draft.updatedMs),
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant
                                    )
                                }
                                Spacer(Modifier.height(2.dp))
                                Text(
                                    buildString {
                                        append(draft.format.uppercase())
                                        if (draft.to.isNotBlank()) append(" · To: ${draft.to}")
                                        if (draft.attachmentCount > 0) append(" · ${draft.attachmentCount} att")
                                    },
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.primary,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                if (draft.body.isNotBlank()) {
                                    Spacer(Modifier.height(2.dp))
                                    Text(
                                        draft.body.replace('\n', ' ').take(96),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                        maxLines = 1,
                                        overflow = TextOverflow.Ellipsis
                                    )
                                }
                            }
                            IconButton(onClick = { state.deleteLocalDraft(draft.draftId) }) {
                                Icon(
                                    Icons.Default.DeleteOutline,
                                    contentDescription = "Delete Draft",
                                    tint = MaterialTheme.colorScheme.onSurfaceVariant
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
@Composable
private fun CompactSettingsPane(
    state: BurnMailState,
    showBackButton: Boolean,
    modifier: Modifier = Modifier
) {
    val style = LocalMaterialDesignStyle.current
    val isDark = LocalIsDarkTheme.current
    val presets = presetsForStyle(style)
    var eraMenuExpanded by remember { mutableStateOf(false) }

    Column(modifier = modifier.background(MaterialTheme.colorScheme.surface)) {
        TopAppBar(
            colors = TopAppBarDefaults.topAppBarColors(containerColor = Color.Transparent),
            title = {
                Text(
                    "Settings & Sync",
                    style = if (style == MaterialDesignStyle.M3Expressive)
                        MaterialTheme.typography.headlineSmall
                    else MaterialTheme.typography.titleLarge
                )
            },
            navigationIcon = {
                if (showBackButton) {
                    IconButton(onClick = { state.compactPane = CompactPane.List }) {
                        Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                    }
                }
            }
        )

        Column(
            verticalArrangement = Arrangement.spacedBy(14.dp),
            modifier = Modifier
                .weight(1f)
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 8.dp)
        ) {
            // 1. PrimaryContainer burnmail:// Cross-Device Sync Hero Card
            Surface(
                color = MaterialTheme.colorScheme.primaryContainer,
                contentColor = MaterialTheme.colorScheme.onPrimaryContainer,
                shape = RoundedCornerShape(20.dp),
                modifier = Modifier.fillMaxWidth()
            ) {
                Column(
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                    modifier = Modifier.padding(18.dp)
                ) {
                    Text(
                        "burnmail:// Cross-Device Sync",
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.Bold
                    )
                    Text(
                        if (state.accounts.isEmpty()) {
                            "No accounts paired yet · Scan a desktop QR code to transfer OAuth2 & IMAP settings securely with AES-256-GCM."
                        } else {
                            "${state.accounts.size} account(s) connected · Transfer configs & tokens over LAN or offline multi-frame QR."
                        },
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.85f)
                    )
                }
            }

            // 2. 54dp Connected 2-Button Action Pair: Scan Import (filled) + Export QR (tonal)
            ExpressiveConnectedActionPair(
                leftLabel = "Scan Import",
                leftIcon = Icons.Default.QrCodeScanner,
                leftFilled = true,
                onLeftClick = {
                    state.pendingImportPayload = null
                    state.importDialogOpen = true
                },
                rightLabel = "Export QR",
                rightIcon = Icons.Default.QrCode2,
                rightFilled = false,
                onRightClick = { state.exportQrDialogOpen = true }
            )

            // 3. Outlined ExposedDropdownMenuBox Material Design Era Selector
            val eraOptions = listOf(
                MaterialDesignStyle.M3Expressive to "Material 3 Expressive (Default)",
                MaterialDesignStyle.M3Baseline to "Material 3 Standard",
                MaterialDesignStyle.M2Classic to "Material Design 2 Classic"
            )
            val currentEraLabel = eraOptions.firstOrNull { it.first == state.settings.designStyle }?.second
                ?: state.settings.designStyle.displayName

            ExposedDropdownMenuBox(
                expanded = eraMenuExpanded,
                onExpandedChange = { eraMenuExpanded = !eraMenuExpanded }
            ) {
                OutlinedTextField(
                    value = currentEraLabel,
                    onValueChange = {},
                    readOnly = true,
                    label = { Text("Material Design Era") },
                    leadingIcon = { Icon(Icons.Default.Palette, contentDescription = null) },
                    trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = eraMenuExpanded) },
                    singleLine = true,
                    shape = RoundedCornerShape(16.dp),
                    modifier = Modifier
                        .fillMaxWidth()
                        .menuAnchor(MenuAnchorType.PrimaryNotEditable)
                )
                ExposedDropdownMenu(
                    expanded = eraMenuExpanded,
                    onDismissRequest = { eraMenuExpanded = false },
                    shape = RoundedCornerShape(18.dp)
                ) {
                    for ((era, label) in eraOptions) {
                        DropdownMenuItem(
                            text = {
                                Text(
                                    label,
                                    fontWeight = if (era == state.settings.designStyle) FontWeight.Bold else FontWeight.Normal
                                )
                            },
                            onClick = {
                                eraMenuExpanded = false
                                state.updateSettings(state.settings.copy(designStyle = era))
                            }
                        )
                    }
                }
            }

            // 4. Compact Brand Accent Palette Swatches
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
                modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())
            ) {
                presets.forEachIndexed { idx, preset ->
                    val selected = state.settings.accentIndex == idx && (!state.settings.useDynamicColor || !PlatformServices.supportsDynamicColor)
                    Box(
                        contentAlignment = Alignment.Center,
                        modifier = Modifier
                            .size(36.dp)
                            .clip(if (selected && style == MaterialDesignStyle.M3Expressive) RoundedCornerShape(12.dp) else CircleShape)
                            .background(preset.primaryLight)
                            .border(
                                width = if (selected) 3.dp else 1.dp,
                                color = if (selected) MaterialTheme.colorScheme.onSurface else Color.Transparent,
                                shape = if (selected && style == MaterialDesignStyle.M3Expressive) RoundedCornerShape(12.dp) else CircleShape
                            )
                            .clickable {
                                state.updateSettings(
                                    state.settings.copy(
                                        accentIndex = idx,
                                        useDynamicColor = false
                                    )
                                )
                            }
                    ) {
                        if (selected) {
                            Icon(Icons.Default.Check, contentDescription = preset.name, tint = Color.White, modifier = Modifier.size(18.dp))
                        }
                    }
                }
            }

            // 5. M3E Stacked Connected Settings List (3dp gap, 28dp outer / 8dp inner corners)
            val showDynamicRow = PlatformServices.supportsDynamicColor && style != MaterialDesignStyle.M2Classic
            val showKeepAliveRow = PlatformServices.supportsKeepAliveService
            val totalRows = 3 + (if (showDynamicRow) 1 else 0) + (if (showKeepAliveRow) 1 else 0)
            var rowIdx = 0

            Column(verticalArrangement = Arrangement.spacedBy(3.dp)) {
                if (showDynamicRow) {
                    ExpressiveStackedSwitchRow(
                        title = "Dynamic Color (Material You)",
                        subtitle = "Adapt surfaces & accents to Android wallpaper",
                        icon = Icons.Default.ColorLens,
                        checked = state.settings.useDynamicColor,
                        onCheckedChange = { state.updateSettings(state.settings.copy(useDynamicColor = it)) },
                        index = rowIdx++,
                        count = totalRows
                    )
                }
                ExpressiveStackedSwitchRow(
                    title = "Dark Mode",
                    subtitle = when (state.settings.themeMode) {
                        ThemeMode.Dark -> "Always dark theme"
                        ThemeMode.Light -> "Always light theme"
                        ThemeMode.System -> if (isDark) "Following system (Dark)" else "Following system (Light)"
                    },
                    icon = Icons.Default.DarkMode,
                    checked = isDark,
                    onCheckedChange = { nextDark ->
                        state.updateSettings(
                            state.settings.copy(
                                themeMode = if (nextDark) ThemeMode.Dark else ThemeMode.Light
                            )
                        )
                    },
                    index = rowIdx++,
                    count = totalRows
                )
                if (showKeepAliveRow) {
                    ExpressiveStackedSwitchRow(
                        title = "IMAP IDLE Keep-Alive",
                        subtitle = if (PlatformServices.supportsBatteryOptimizationWhitelist)
                            "Foreground service keeps instant mail push alive"
                        else
                            "Keep tray & background sync running",
                        icon = Icons.Default.Sync,
                        checked = state.settings.keepAliveEnabled,
                        onCheckedChange = { state.updateSettings(state.settings.copy(keepAliveEnabled = it)) },
                        index = rowIdx++,
                        count = totalRows
                    )
                }
                ExpressiveStackedActionRow(
                    title = "Manage & Add Accounts",
                    subtitle = if (state.accounts.isEmpty())
                        "Sign in with Outlook OAuth 2.0 or add IMAP/SMTP"
                    else
                        state.accounts.joinToString(" · ") { it.email },
                    icon = Icons.Default.ManageAccounts,
                    onClick = { state.settingsOpen = true },
                    index = rowIdx++,
                    count = totalRows
                )
                ExpressiveStackedActionRow(
                    title = "Test Native Notification",
                    subtitle = "Send a local push notification to verify alerts",
                    icon = Icons.Default.NotificationsActive,
                    onClick = {
                        PlatformServices.showNotification(
                            "BurnMail Notification",
                            "Instant mail notifications & IMAP IDLE keep-alive are ready!"
                        )
                        state.snackbarMessage = "Test notification sent"
                    },
                    index = rowIdx,
                    count = totalRows
                )
            }

            Spacer(Modifier.height(12.dp))
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun SettingsDialog(
    state: BurnMailState,
    onDismiss: () -> Unit
) {
    val style = LocalMaterialDesignStyle.current
    val presets = presetsForStyle(style)
    var addMode by remember { mutableStateOf(false) }
    var email by remember { mutableStateOf("") }
    var password by remember { mutableStateOf("") }
    var imapHost by remember { mutableStateOf("") }
    var smtpHost by remember { mutableStateOf("") }
    var directProxy by remember { mutableStateOf(false) }

    AlertDialog(
        onDismissRequest = onDismiss,
        shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(28.dp),
        containerColor = if (style == MaterialDesignStyle.M2Classic) {
            if (LocalIsDarkTheme.current) m2DarkSurfaceColor(24.dp) else Color.White
        } else {
            MaterialTheme.colorScheme.surfaceContainerHigh
        },
        title = { Text("Settings & Material Design") },
        text = {
            Column(
                verticalArrangement = Arrangement.spacedBy(12.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(max = 540.dp)
                    .verticalScroll(rememberScrollState())
            ) {
                // 1. Material Design Era Selector (MD2 Classic | MD3 | MD3 Expressive)
                Text("Material Design Style", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    val eraMeta = listOf(
                        MaterialDesignStyle.M3Expressive to "Material 3 Expressive",
                        MaterialDesignStyle.M2Classic to "Material Design 2",
                        MaterialDesignStyle.M3Baseline to "Material 3 Standard"
                    )
                    for ((era, title) in eraMeta) {
                        val selected = state.settings.designStyle == era
                        val cardShape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(16.dp)
                        Surface(
                            color = if (selected) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceContainerLow,
                            shape = cardShape,
                            border = BorderStroke(
                                if (selected) 2.dp else 1.dp,
                                if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant
                            ),
                            modifier = Modifier
                                .fillMaxWidth()
                                .clip(cardShape)
                                .clickable { state.updateSettings(state.settings.copy(designStyle = era)) }
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp)
                            ) {
                                RadioButton(
                                    selected = selected,
                                    onClick = { state.updateSettings(state.settings.copy(designStyle = era)) }
                                )
                                Spacer(Modifier.width(8.dp))
                                Text(title, style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.SemiBold)
                            }
                        }
                    }
                }

                HorizontalDivider()

                // 2. Appearance (Light / Dark / System + Dynamic Color + Brand Swatches)
                Text("Theme & Palette", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    for (mode in ThemeMode.entries) {
                        FilterChip(
                            selected = state.settings.themeMode == mode,
                            onClick = { state.updateSettings(state.settings.copy(themeMode = mode)) },
                            label = { Text(mode.name, maxLines = 1, softWrap = false) }
                        )
                    }
                }

                if (PlatformServices.supportsDynamicColor && style != MaterialDesignStyle.M2Classic) {
                    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                        Text("Material You Dynamic Color", modifier = Modifier.weight(1f))
                        Switch(
                            checked = state.settings.useDynamicColor,
                            onCheckedChange = { state.updateSettings(state.settings.copy(useDynamicColor = it)) }
                        )
                    }
                }

                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    presets.forEachIndexed { idx, preset ->
                        val selected = state.settings.accentIndex == idx
                        Box(
                            contentAlignment = Alignment.Center,
                            modifier = Modifier
                                .size(34.dp)
                                .clip(if (style == MaterialDesignStyle.M3Expressive && selected) RoundedCornerShape(10.dp) else CircleShape)
                                .background(preset.primaryLight)
                                .border(
                                    width = if (selected) 3.dp else 1.dp,
                                    color = if (selected) MaterialTheme.colorScheme.onSurface else Color.Transparent,
                                    shape = if (style == MaterialDesignStyle.M3Expressive && selected) RoundedCornerShape(10.dp) else CircleShape
                                )
                                .clickable { state.updateSettings(state.settings.copy(accentIndex = idx)) }
                        ) {
                            if (selected) {
                                Icon(Icons.Default.Check, contentDescription = preset.name, tint = Color.White, modifier = Modifier.size(18.dp))
                            }
                        }
                    }
                }

                HorizontalDivider()

                // 3. Auto-Refresh Inbox interval (default 15 min)
                Text("Auto-Refresh Inbox", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    for (mins in kAutoRefreshPresets) {
                        FilterChip(
                            selected = state.settings.autoRefreshMinutes == mins,
                            onClick = { state.updateSettings(state.settings.copy(autoRefreshMinutes = mins)) },
                            label = { Text(formatAutoRefreshLabel(mins), maxLines = 1, softWrap = false) }
                        )
                    }
                }

                HorizontalDivider()

                // 3b. Notifications & Background Keep-Alive
                Text("Notifications & Keep-Alive", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                if (PlatformServices.supportsKeepAliveService) {
                    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text("Background Keep-Alive", style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                            Text(
                                if (PlatformServices.supportsBatteryOptimizationWhitelist)
                                    "Foreground service keeps IMAP IDLE alive"
                                else
                                    "Minimize to system tray when closed",
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant
                            )
                        }
                        Switch(
                            checked = state.settings.keepAliveEnabled,
                            onCheckedChange = { enabled ->
                                state.updateSettings(state.settings.copy(keepAliveEnabled = enabled))
                            }
                        )
                    }
                }
                var batteryIgnored by remember { mutableStateOf(PlatformServices.isBatteryOptimizationIgnored()) }
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    if (PlatformServices.supportsBatteryOptimizationWhitelist) {
                        FilledTonalButton(
                            onClick = {
                                PlatformServices.requestIgnoreBatteryOptimizations()
                                batteryIgnored = PlatformServices.isBatteryOptimizationIgnored()
                            }
                        ) {
                            Text(
                                if (batteryIgnored) "Battery: Unrestricted" else "Ignore Battery Optimization",
                                maxLines = 1,
                                softWrap = false
                            )
                        }
                    }
                    OutlinedButton(
                        onClick = {
                            PlatformServices.showNotification(
                                "BurnMail Notification",
                                "Instant mail notifications & IMAP IDLE keep-alive are ready!"
                            )
                            state.snackbarMessage = "Test notification sent"
                        }
                    ) {
                        Text("Test Notification", maxLines = 1, softWrap = false)
                    }
                }

                HorizontalDivider()

                // 3c. Config Transfer via burnmail:// Protocol & QR Code
                Text("Config Sync (QR & burnmail://)", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                Text(
                    "Export settings & accounts as a scannable burnmail:// QR code, or scan on mobile to import.",
                    style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant
                )
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    FilledTonalButton(
                        onClick = {
                            onDismiss()
                            state.exportQrDialogOpen = true
                        }
                    ) {
                        Icon(Icons.Default.QrCode2, contentDescription = null, modifier = Modifier.size(16.dp))
                        Spacer(Modifier.width(6.dp))
                        Text("Export QR", maxLines = 1, softWrap = false)
                    }
                    OutlinedButton(
                        onClick = {
                            onDismiss()
                            state.pendingImportPayload = null
                            state.importDialogOpen = true
                        }
                    ) {
                        Icon(Icons.Default.QrCodeScanner, contentDescription = null, modifier = Modifier.size(16.dp))
                        Spacer(Modifier.width(6.dp))
                        Text("Import / Scan", maxLines = 1, softWrap = false)
                    }
                }

                HorizontalDivider()

                // 4. Connected Accounts
                Text("Connected Accounts", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp)
                ) {
                    FilledTonalButton(
                        onClick = { state.startOutlookOAuth(directProxy) },
                        enabled = !state.oauthBusy
                    ) {
                        Text(
                            if (state.oauthBusy) "Waiting..." else "Sign in with Outlook",
                            maxLines = 1,
                            softWrap = false
                        )
                    }
                    OutlinedButton(onClick = { addMode = !addMode }) {
                        Text(
                            if (addMode) "Cancel" else "+ Add IMAP",
                            maxLines = 1,
                            softWrap = false
                        )
                    }
                }

                if (addMode) {
                    OutlinedTextField(value = email, onValueChange = { email = it }, label = { Text("Email") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                    OutlinedTextField(
                        value = password,
                        onValueChange = { password = it },
                        label = { Text("Password / App Password") },
                        visualTransformation = PasswordVisualTransformation(),
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth()
                    )
                    OutlinedTextField(value = imapHost, onValueChange = { imapHost = it }, label = { Text("IMAP Host (993)") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                    OutlinedTextField(value = smtpHost, onValueChange = { smtpHost = it }, label = { Text("SMTP Host (465)") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Checkbox(checked = directProxy, onCheckedChange = { directProxy = it })
                        Text("Bypass system proxy (Direct)")
                    }
                    Button(
                        onClick = {
                            state.addManualAccount(email, password, imapHost, smtpHost, directProxy)
                            addMode = false
                            email = ""
                            password = ""
                        },
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text("Save & Connect")
                    }
                } else if (state.accounts.isEmpty()) {
                    Text("No accounts connected yet.", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                } else {
                    for (acc in state.accounts) {
                        Surface(
                            color = MaterialTheme.colorScheme.surfaceContainerLow,
                            shape = if (style == MaterialDesignStyle.M2Classic) RoundedCornerShape(4.dp) else RoundedCornerShape(12.dp),
                            modifier = Modifier.fillMaxWidth()
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp)
                            ) {
                                Column(modifier = Modifier.weight(1f)) {
                                    Text(acc.email, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                                    Text(
                                        buildString {
                                            append(acc.imapHost.ifEmpty { "Preset" })
                                            if (acc.authKind == AuthKinds.OAUTH2_XOAUTH2) append(" · OAuth 2.0")
                                        },
                                        style = MaterialTheme.typography.labelSmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant
                                    )
                                }
                                TextButton(onClick = { state.removeAccount(acc.accountId) }) {
                                    Text("Remove")
                                }
                            }
                        }
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss) {
                Text(if (style == MaterialDesignStyle.M2Classic) "CLOSE" else "Close")
            }
        }
    )
}
