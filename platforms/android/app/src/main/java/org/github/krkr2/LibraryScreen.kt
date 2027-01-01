package org.github.krkr2

import android.content.Context
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.clickable
import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.grid.*
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.List
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.*
import androidx.compose.material.icons.outlined.FavoriteBorder
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.livedata.observeAsState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.toArgb
import androidx.core.view.WindowCompat
import android.graphics.drawable.ColorDrawable
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import coil.compose.AsyncImage
import kotlinx.coroutines.launch
import org.github.krkr2.ui.theme.KrkrTheme
import java.io.File

fun installLibrary(activity: LauncherActivity, library: GameLibrary) {
    activity.setContent {
        CompositionLocalProvider(LocalConfiguration provides activity.launcherConfiguration.value) {
            val dark = isSystemInDarkTheme()
            KrkrTheme(darkTheme = dark) {
                val windowColor = MaterialTheme.colorScheme.surface.toArgb()
                SideEffect {
                    val window = activity.window
                    window.setBackgroundDrawable(ColorDrawable(windowColor))
                    WindowCompat.getInsetsController(window, window.decorView).apply {
                        isAppearanceLightStatusBars = !dark
                        isAppearanceLightNavigationBars = !dark
                    }
                }
                LibraryScreen(activity, library)
                // The updater belongs to the whole launcher, not to the About tab.
                activity.updates.state?.let { UpdateDialog(activity, activity.updates, it) }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun LibraryScreen(activity: LauncherActivity, library: GameLibrary) {
    val prefs = remember { activity.getPreferences(Context.MODE_PRIVATE) }
    var favorites by remember { mutableStateOf(prefs.getStringSet("favorites", null).orEmpty().toSet()) }
    var excluded by remember { mutableStateOf(prefs.getStringSet("excluded", null).orEmpty().toSet()) }
    var inclusion by rememberSaveable { mutableStateOf(mapOf<String, Inclusion>()) }
    val notices = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()
    fun exclude(path: String, hide: Boolean) {
        excluded = if (hide) excluded + path else excluded - path
        prefs.edit().putStringSet("excluded", excluded).apply()
    }
    val busy by library.busy().observeAsState(false)
    val snapshot by library.index().observeAsState()
    val folders = remember(snapshot) { snapshot?.folders.orEmpty() }
    val found by library.found().observeAsState(0)
    val progress by library.progress().observeAsState()
    val path by activity.recent.observeAsState()
    val scanned = snapshot?.games
    val groups = remember(scanned, folders) {
        groupGames(folders, scanned.orEmpty())
    }
    val games = remember(groups, scanned) { scanned?.let { groups.values.flatten() } }
    val recent = games?.firstOrNull { it.file.path == path && it.file.path !in excluded }
    var tab by rememberSaveable { mutableIntStateOf(if (activity.settings.favoritesOnly) 1 else 0) }
    var query by rememberSaveable { mutableStateOf("") }
    var searching by rememberSaveable { mutableStateOf(false) }
    var filter by rememberSaveable { mutableIntStateOf(0) }
    var editing by rememberSaveable { mutableStateOf<String?>(null) }
    var about by rememberSaveable { mutableStateOf(false) }
    val selected = games?.firstOrNull { it.file.path == editing }
    val tabs = listOf(R.string.library, R.string.favorites, R.string.preferences)
    val icons = listOf(Icons.AutoMirrored.Filled.List, Icons.Default.Favorite, Icons.Default.Settings)
    fun select(index: Int) {
        if (index != 2) {
            try {
                activity.settings.saveFavoritesOnly(index == 1)
            } catch (failure: Exception) {
                activity.showError(failure.message)
                return
            }
        }
        editing = null
        about = false
        tab = index
        query = ""
        searching = false
        filter = 0
    }
    BackHandler(selected != null || searching || tab != 0 || about) {
        when {
            selected != null -> editing = null
            about -> about = false
            else -> select(if (searching) tab else 0)
        }
    }
    val showControls = selected == null && !about && tab != 2 && !games.isNullOrEmpty()
    Scaffold(
        snackbarHost = { SnackbarHost(notices) },
        topBar = {
            TopAppBar(navigationIcon = {
                if (selected != null || about) IconButton({ if (about) about = false else editing = null }) {
                    Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.back))
                }
            }, title = {
                if (about) Text(stringResource(R.string.about_feedback), maxLines = 1, overflow = TextOverflow.Ellipsis)
                else if (selected != null) Text(selected.title, maxLines = 1, overflow = TextOverflow.Ellipsis)
                else if (searching) {
                    val focus = remember { FocusRequester() }
                    LaunchedEffect(Unit) { focus.requestFocus() }
                    OutlinedTextField(query, { query = it }, Modifier.focusRequester(focus),
                        singleLine = true,
                        placeholder = { Text(stringResource(R.string.search_games)) })
                } else Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(stringResource(tabs[tab]), Modifier.weight(1f, fill = false),
                        maxLines = 1, overflow = TextOverflow.Ellipsis, fontWeight = FontWeight.Bold)
                    if (tab == 0 && showControls) Text(games.orEmpty().size.toString(),
                        Modifier.padding(start = 10.dp), style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }, actions = {
                if (showControls) {
                    IconButton(onClick = { searching = !searching; query = "" }) {
                        if (searching) Icon(Icons.Default.Close, stringResource(R.string.close))
                        else Icon(Icons.Default.Search, stringResource(R.string.search_games))
                    }
                    if (!searching) FilterMenu(filter) { filter = it }
                }
                if (selected == null && tab == 0 && !searching && (showControls || folders.isNotEmpty())) {
                    FilledIconButton(onClick = activity::addScanPath, enabled = !busy) {
                        Icon(Icons.Default.Add, stringResource(R.string.add_scan_path))
                    }
                    Spacer(Modifier.width(12.dp))
                }
            })
        },
        bottomBar = {
            if (selected == null && !about) NavigationBar {
                tabs.forEachIndexed { index, title ->
                    NavigationBarItem(tab == index, { select(index) },
                        icon = { Icon(icons[index], null) }, label = { Text(stringResource(title)) })
                }
            }
        }
    ) { padding ->
        val body = Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding)
        if (about) {
            AboutScreen(activity, body)
        } else if (selected != null || tab == 2) {
            key(selected?.file) { SettingsScreen(activity, library, body, selected?.file) { about = true } }
        } else {
            val visible = remember(games, favorites, excluded, tab, filter, query) {
                games.orEmpty().filter {
                    (tab == 0 || (it.file.path in favorites && it.file.path !in excluded)) &&
                        it.title.contains(query.trim(), ignoreCase = true) &&
                        (filter == 0 || (filter == 1) == (it.cover != null))
                }
            }
            val grid = rememberLazyGridState()
            LaunchedEffect(tab, filter, query) {
                if (grid.layoutInfo.totalItemsCount > 0) grid.scrollToItem(0)
            }
            Column(body) {
                if (snapshot == null) {
                    Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                        Column(horizontalAlignment = Alignment.CenterHorizontally,
                            verticalArrangement = Arrangement.spacedBy(12.dp)) {
                            CircularProgressIndicator()
                            Text(stringResource(R.string.loading_library),
                                color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                    return@Column
                }
                if (tab == 1 && !busy && games != null && visible.isEmpty() && filter == 0 && query.isBlank()) {
                    if (games.isNullOrEmpty()) EmptyLibrary(activity) else EmptyFavorites()
                    return@Column
                }
                if (filter != 0) {
                    InputChip(selected = true, onClick = { filter = 0 },
                        label = { Text(stringResource(if (filter == 1) R.string.with_cover else R.string.without_cover)) },
                        trailingIcon = { Icon(Icons.Default.Close, stringResource(R.string.close), Modifier.size(16.dp)) },
                        modifier = Modifier.padding(horizontal = 16.dp))
                }
                if (busy) {
                    val processed = progress?.first ?: 0
                    val total = progress?.second ?: 0
                    if (total == 0) LinearProgressIndicator(Modifier.fillMaxWidth())
                    else LinearProgressIndicator({ processed.toFloat() / total }, Modifier.fillMaxWidth())
                    Text(if (total == 0) stringResource(R.string.importing, found)
                        else stringResource(R.string.reading_games, processed, total),
                        Modifier.padding(16.dp, 8.dp))
                }
                LazyVerticalGrid(GridCells.Adaptive(140.dp), state = grid,
                    contentPadding = PaddingValues(16.dp, 8.dp, 16.dp, 20.dp),
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    val last = recent
                    if (last != null && tab == 0 && !searching && filter == 0) {
                        item(span = { GridItemSpan(maxLineSpan) }) {
                            RecentCard(last, !busy) { activity.play(last.file.path, last.entry, last.title) }
                        }
                    }
                    if (!busy && games != null && visible.isEmpty() &&
                        (tab == 1 || folders.isEmpty() || query.isNotBlank() || filter != 0)) {
                        item(span = { GridItemSpan(maxLineSpan) }) {
                            when {
                                games.isNullOrEmpty() && tab == 0 -> EmptyLibrary(activity)
                                else -> Text(stringResource(R.string.no_matches))
                            }
                        }
                    }
                    val sections: Map<String?, List<Game>> =
                        if (tab == 1) mapOf(null to visible) else groups
                    val matches = visible.toHashSet()
                    for ((folder, entries) in sections) {
                        val folderId = folder.orEmpty()
                        val mode = if (tab == 1) Inclusion.INCLUDED
                            else inclusion[folderId] ?: Inclusion.INCLUDED
                        val candidates = entries.filter { it in matches }
                        if (candidates.isEmpty() && (filter != 0 || query.isNotBlank())) continue
                        val members = candidates.filter { mode.accepts(it.file.path in excluded) }
                        if (tab == 0) item(span = { GridItemSpan(maxLineSpan) }) {
                            Row(Modifier.padding(top = 6.dp), verticalAlignment = Alignment.CenterVertically) {
                                val name = folder?.let { File(it).name.ifEmpty { it } }
                                    ?: stringResource(R.string.other_games)
                                Box(Modifier.weight(1f)) {
                                    FolderMenu(name, members.size, mode) {
                                        inclusion = inclusion + (folderId to it)
                                    }
                                }
                                if (folder != null) IconButton(
                                    { activity.refreshFolder(folder) }, enabled = !busy
                                ) {
                                    Icon(Icons.Default.Refresh, stringResource(R.string.refresh_folder),
                                        Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
                                }
                            }
                        }
                        items(members, key = { it.file.path }) { game ->
                            val key = game.file.path
                            val liked = key in favorites
                            val hidden = key in excluded
                            GameCard(game, liked, hidden, !busy, { activity.play(key, game.entry, game.title) },
                                if (tab == 0) ({ editing = key }) else null,
                                onExclude = {
                                    exclude(key, !hidden)
                                    if (!hidden) scope.launch {
                                        notices.currentSnackbarData?.dismiss()
                                        val result = notices.showSnackbar(
                                            activity.getString(R.string.excluded_notice),
                                            activity.getString(R.string.undo),
                                            duration = SnackbarDuration.Short)
                                        if (result == SnackbarResult.ActionPerformed) exclude(key, false)
                                    }
                                }) {
                                favorites = if (liked) favorites - key else favorites + key
                                prefs.edit().putStringSet("favorites", favorites).apply()
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun FolderMenu(name: String, count: Int, mode: Inclusion, select: (Inclusion) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    fun label(value: Inclusion) = when (value) {
        Inclusion.ALL -> R.string.include_all
        Inclusion.EXCLUDED -> R.string.excluded_only
        Inclusion.INCLUDED -> R.string.included_only
    }
    Box {
        Row(Modifier.heightIn(min = 48.dp).clickable { expanded = true },
            verticalAlignment = Alignment.CenterVertically) {
            Text(name, Modifier.weight(1f, fill = false), style = MaterialTheme.typography.titleMedium,
                fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(count.toString(), Modifier.padding(start = 8.dp),
                style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (mode != Inclusion.INCLUDED) Text(stringResource(label(mode)),
                Modifier.padding(start = 8.dp), style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.primary)
            Icon(Icons.Default.ArrowDropDown, stringResource(label(mode)),
                tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        DropdownMenu(expanded, { expanded = false }) {
            Inclusion.entries.forEach { value ->
                DropdownMenuItem(text = { Text(stringResource(label(value))) },
                    trailingIcon = { if (mode == value) Icon(Icons.Default.Check, null) }, onClick = {
                    select(value)
                    expanded = false
                })
            }
        }
    }
}

@Composable
private fun FilterMenu(filter: Int, select: (Int) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    val options = listOf(R.string.all_games, R.string.with_cover, R.string.without_cover)
    Box {
        IconButton(onClick = { expanded = true }) {
            val color = if (filter == 0) LocalContentColor.current else MaterialTheme.colorScheme.primary
            val description = stringResource(if (filter == 0) R.string.filter_games else options[filter])
            Box {
                Icon(painterResource(R.drawable.ic_filter), description, tint = color)
                if (filter != 0) Box(Modifier.align(Alignment.BottomEnd).size(7.dp)
                    .background(color, CircleShape))
            }
        }
        DropdownMenu(expanded, { expanded = false }) {
            options.forEachIndexed { index, id ->
                DropdownMenuItem(text = { Text(stringResource(id)) },
                    trailingIcon = { if (index == filter) Icon(Icons.Default.Check, null) },
                    onClick = { select(index); expanded = false })
            }
        }
    }
}

@Composable
private fun RecentCard(game: Game, enabled: Boolean, play: () -> Unit) {
    Surface(shape = RoundedCornerShape(24.dp)) {
        Box(Modifier.fillMaxWidth().heightIn(min = 176.dp)) {
            Artwork(game, Modifier.matchParentSize(), game.background ?: game.cover)
            Box(Modifier.matchParentSize().background(Brush.verticalGradient(
                listOf(Color.Transparent, Color(0xE6161128)))))
            Column(Modifier.align(Alignment.BottomStart).padding(18.dp)) {
                Text(stringResource(R.string.recent), color = Color.White,
                    style = MaterialTheme.typography.labelLarge)
                Text(game.title, color = Color.White, style = MaterialTheme.typography.headlineSmall,
                    fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Spacer(Modifier.height(12.dp))
                Button(play, enabled = enabled, colors = ButtonDefaults.buttonColors(
                    containerColor = MaterialTheme.colorScheme.primaryContainer,
                    contentColor = MaterialTheme.colorScheme.onPrimaryContainer)) {
                    Icon(Icons.Default.PlayArrow, null)
                    Text(stringResource(R.string.resume_game))
                }
            }
        }
    }
}

@Composable
private fun GameCard(
    game: Game, liked: Boolean, hidden: Boolean, enabled: Boolean, play: () -> Unit,
    settings: (() -> Unit)?, onExclude: () -> Unit, toggle: () -> Unit
) {
    var expanded by remember { mutableStateOf(false) }
    Surface(onClick = play, enabled = enabled, shape = RoundedCornerShape(16.dp)) {
        Column {
            Surface(shape = RoundedCornerShape(16.dp)) {
                Artwork(game, Modifier.fillMaxWidth().aspectRatio(1.28f))
            }
            Row(Modifier.padding(start = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                if (liked) Icon(Icons.Default.Favorite, stringResource(R.string.favorites),
                    Modifier.padding(end = 5.dp).size(16.dp), tint = Color(0xFFE51C43))
                Text(game.title, Modifier.weight(1f), maxLines = 2, overflow = TextOverflow.Ellipsis,
                    style = MaterialTheme.typography.titleSmall)
                Box {
                    IconButton({ expanded = true }) {
                        Icon(Icons.Default.MoreVert, stringResource(R.string.game_actions, game.title),
                            tint = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    DropdownMenu(expanded, { expanded = false }) {
                        DropdownMenuItem(
                            text = { Text(stringResource(if (liked) R.string.unfavorite else R.string.favorite_game)) },
                            leadingIcon = {
                                Icon(if (liked) Icons.Default.Favorite else Icons.Outlined.FavoriteBorder,
                                    null, tint = if (liked) Color(0xFFE51C43) else LocalContentColor.current)
                            },
                            onClick = { expanded = false; toggle() })
                        DropdownMenuItem(
                            text = { Text(stringResource(if (hidden) R.string.restore_game else R.string.exclude_game)) },
                            leadingIcon = {
                                if (hidden) Icon(Icons.Default.Add, null)
                                else Icon(painterResource(R.drawable.ic_exclude), null)
                            },
                            onClick = { expanded = false; onExclude() })
                        if (settings != null) {
                            HorizontalDivider()
                            DropdownMenuItem(text = { Text(stringResource(R.string.game_settings)) },
                                leadingIcon = { Icon(Icons.Default.Settings, null) },
                                onClick = { expanded = false; settings() })
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun Artwork(game: Game, modifier: Modifier, image: File? = game.cover) {
    val palettes = listOf(
        listOf(Color(0xFF6454B4), Color(0xFFFFB5AA), Color(0xFF352C69)),
        listOf(Color(0xFF308BA8), Color(0xFFA9E7D8), Color(0xFF114B64)),
        listOf(Color(0xFFB34E79), Color(0xFFFFCD92), Color(0xFF632D52)),
        listOf(Color(0xFF303978), Color(0xFF8BBAFA), Color(0xFF19234D))
    )
    val seed = game.title.hashCode()
    val colors = palettes[seed.and(3)]
    Box(modifier) {
        Canvas(Modifier.matchParentSize()) {
            val w = size.width
            val h = size.height
            drawRect(Brush.verticalGradient(colors))
            val sun = Offset(w * .72f, h * .34f)
            drawCircle(Color.White.copy(.15f), size.minDimension * .2f, sun)
            drawCircle(Color(0xFFFFE9C6), size.minDimension * .13f, sun)
            repeat(4) { layer ->
                val ridge = Path().apply {
                    moveTo(0f, h)
                    for (step in 0..20) {
                        val wave = kotlin.math.sin(step * .45 + layer * 2 + seed % 13)
                        lineTo(w * step / 20, h * (.52f + layer * .117f + wave.toFloat() * .09f))
                    }
                    lineTo(w, h)
                    close()
                }
                drawPath(ridge, colors.last().copy(.38f + layer * .2f))
            }
        }
        image?.let {
            AsyncImage(it, null, Modifier.matchParentSize(), contentScale = ContentScale.Crop)
        }
    }
}

@Composable
private fun EmptyLibrary(activity: LauncherActivity) {
    val colors = MaterialTheme.colorScheme
    Column(Modifier.fillMaxWidth().padding(top = 56.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Box(Modifier.size(124.dp).background(colors.primaryContainer, CircleShape),
            contentAlignment = Alignment.Center) {
            Icon(Icons.AutoMirrored.Filled.List, null, Modifier.size(72.dp),
                tint = colors.onPrimaryContainer)
        }
        Text(stringResource(R.string.empty_library), style = MaterialTheme.typography.headlineSmall)
        Text(stringResource(R.string.no_games), Modifier.padding(horizontal = 24.dp),
            textAlign = androidx.compose.ui.text.style.TextAlign.Center, color = colors.onSurfaceVariant)
        Button(activity::addScanPath, Modifier.widthIn(min = 210.dp)) {
            Text(stringResource(R.string.add_scan_path))
        }
    }
}

@Composable
private fun EmptyFavorites() {
    val colors = MaterialTheme.colorScheme
    Column(Modifier.fillMaxWidth().padding(top = 56.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Icon(Icons.Outlined.FavoriteBorder, null, Modifier.size(72.dp),
            tint = colors.onSurfaceVariant.copy(alpha = .45f))
        Text(stringResource(R.string.favorites_empty),
            style = MaterialTheme.typography.titleMedium)
        Text(stringResource(R.string.favorites_empty_hint),
            Modifier.padding(horizontal = 24.dp),
            textAlign = androidx.compose.ui.text.style.TextAlign.Center,
            color = colors.onSurfaceVariant)
    }
}
