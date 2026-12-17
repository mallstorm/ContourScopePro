package ms.contour.scope.uce

import ms.contour.scope.design.AppIcon
import android.content.Context
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.net.Uri
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import ms.contour.scope.design.SheetFooter
import ms.contour.scope.design.SheetHeading
import ms.contour.scope.design.SheetSearch

/** Разделы списка приложений в порядке показа. */
internal enum class AppGroup(val title: String) {
    AI("Нейросети"), BROWSERS("Браузеры"), MESSENGERS("Мессенджеры"), SOCIAL("Соцсети"), MEDIA("Видео и музыка"),
    GAMES("Игры"), MAPS("Карты"), WORK("Работа"), OTHER("Остальные")
}

internal data class LaunchApp(val pkg: String, val label: String, val group: AppGroup)

internal object AppGroups {
    private val ai = listOf("com.openai.", "com.anthropic.", "com.google.android.apps.bard", "ai.perplexity.", "com.deepseek.", "ai.x.grok",
        "com.microsoft.copilot", "com.mistral.", "ai.qwenlm.", "com.alibaba.qwen", "ru.yandex.alice", "com.poe.android")
    private val messengers = listOf("org.telegram.", "org.thunderdog.", "com.whatsapp", "org.thoughtcrime.securesms", "com.viber.", "com.discord",
        "ru.oneme.", "com.facebook.orca", "jp.naver.line.", "com.tencent.mm", "com.skype.", "im.vector.", "ch.threema.", "com.google.android.apps.messaging")
    private val social = listOf("com.instagram.", "com.vkontakte.", "com.vk.im", "com.twitter.", "com.facebook.katana", "com.facebook.lite",
        "com.zhiliaoapp.musically", "com.ss.android.ugc", "com.reddit.", "ru.ok.android", "com.snapchat.", "com.pinterest", "com.linkedin.")
    private val media = listOf("com.google.android.youtube", "com.google.android.apps.youtube", "app.revanced.android.youtube", "com.netflix.",
        "tv.twitch.", "com.spotify.", "ru.rutube.", "ru.kinopoisk", "com.vk.vkvideo", "org.videolan.", "ru.yandex.music", "com.soundcloud.")
    private val browsers = listOf("com.android.chrome", "com.chrome.", "org.mozilla.", "com.microsoft.emmx", "com.brave.browser", "com.opera.",
        "com.yandex.browser", "com.sec.android.app.sbrowser", "com.duckduckgo.", "com.vivaldi.", "org.chromium.", "com.mi.globalbrowser", "com.kiwibrowser.")

    /** Известные приложения — по имени пакета, остальные — по тому, что они объявили о себе системе. */
    fun of(pkg: String, category: Int, browser: Boolean): AppGroup {
        fun known(list: List<String>) = list.any { pkg.startsWith(it) }
        return when {
            known(ai) -> AppGroup.AI
            known(messengers) -> AppGroup.MESSENGERS
            known(social) -> AppGroup.SOCIAL
            known(media) -> AppGroup.MEDIA
            known(browsers) || browser -> AppGroup.BROWSERS
            else -> when (category) {
                ApplicationInfo.CATEGORY_GAME -> AppGroup.GAMES
                ApplicationInfo.CATEGORY_AUDIO, ApplicationInfo.CATEGORY_VIDEO -> AppGroup.MEDIA
                ApplicationInfo.CATEGORY_SOCIAL -> AppGroup.SOCIAL
                ApplicationInfo.CATEGORY_MAPS -> AppGroup.MAPS
                ApplicationInfo.CATEGORY_PRODUCTIVITY -> AppGroup.WORK
                else -> AppGroup.OTHER
            }
        }
    }

    fun load(context: Context): List<LaunchApp> {
        val pm = context.packageManager
        val web = runCatching {
            pm.queryIntentActivities(Intent(Intent.ACTION_VIEW, Uri.parse("http://example.com")).addCategory(Intent.CATEGORY_BROWSABLE), PackageManager.MATCH_ALL)
                .map { it.activityInfo.packageName }.toSet()
        }.getOrDefault(emptySet())
        return launchableApps(context).map { (pkg, label) ->
            val category = runCatching { pm.getApplicationInfo(pkg, 0).category }.getOrDefault(ApplicationInfo.CATEGORY_UNDEFINED)
            LaunchApp(pkg, label, of(pkg, category, pkg in web))
        }
    }

    fun icon(group: AppGroup): ImageVector = when (group) {
        AppGroup.AI -> Icons.Rounded.AutoAwesome
        AppGroup.BROWSERS -> Icons.Rounded.Language
        AppGroup.MESSENGERS -> Icons.Rounded.Forum
        AppGroup.SOCIAL -> Icons.Rounded.Groups
        AppGroup.MEDIA -> Icons.Rounded.PlayCircle
        AppGroup.GAMES -> Icons.Rounded.SportsEsports
        AppGroup.MAPS -> Icons.Rounded.Map
        AppGroup.WORK -> Icons.Rounded.Work
        AppGroup.OTHER -> Icons.Rounded.Apps
    }
}

private const val COLUMNS = 4

/** Добавление приложений: разделы гармошкой, внутри — сетка значков; можно отметить несколько сразу. */
@Composable
internal fun AddAppsPanel(apps: List<LaunchApp>, onAdd: (List<LaunchApp>, Boolean) -> Unit, modifier: Modifier = Modifier,
                          startOpen: AppGroup? = null, intoCard: String? = null, startChosen: List<LaunchApp> = emptyList(),
                          loading: Boolean = false, close: () -> Unit = {}) {
    var search by rememberSaveable { mutableStateOf("") }
    var open by rememberSaveable { mutableStateOf(startOpen) }
    var chosen by remember { mutableStateOf(startChosen) }
    fun toggle(app: LaunchApp) {
        chosen = if (chosen.any { it.pkg == app.pkg }) chosen.filter { it.pkg != app.pkg } else chosen + app
    }
    val query = search.trim()
    val found = if (query.isEmpty()) apps else apps.filter { it.label.contains(query, true) || it.pkg.contains(query, true) }
    val groups = AppGroup.entries.mapNotNull { g -> found.filter { it.group == g }.takeIf { it.isNotEmpty() }?.let { g to it } }

    Column(modifier.fillMaxWidth()) {
        LazyColumn(Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(start = 16.dp, end = 16.dp, bottom = 10.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp)) {
            item {
                Column(Modifier.padding(bottom = 6.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    SheetHeading("Добавить приложения", intoCard?.let { "В карточку «$it»" } ?: "Карточки приложений",
                        Icons.Rounded.Apps, close)
                    SheetSearch(search, { search = it })
                }
            }
            if (loading) item { LinearProgressIndicator(Modifier.fillMaxWidth()) }
            else if (found.isEmpty()) item {
                Text(if (apps.isEmpty()) "Все доступные приложения уже в карточках" else "Ничего не найдено",
                    Modifier.padding(12.dp), style = MaterialTheme.typography.bodyMedium)
            }
            if (query.isNotEmpty()) items(found.chunked(COLUMNS), key = { row -> "s" + row.first().pkg }) { row -> AppRow(row, chosen, ::toggle) }
            else items(groups, key = { it.first.name }) { (group, members) ->
                val expanded = open == group
                AccordionSection(expanded, { open = if (expanded) null else group }, header = {
                    Box(Modifier.size(40.dp).clip(RoundedCornerShape(13.dp)).background(MaterialTheme.colorScheme.primaryContainer), contentAlignment = Alignment.Center) {
                        Icon(AppGroups.icon(group), null, tint = MaterialTheme.colorScheme.onPrimaryContainer)
                    }
                    Column(Modifier.weight(1f)) {
                        Text(group.title, style = MaterialTheme.typography.titleSmall)
                        val marked = chosen.count { it.group == group }
                        Text("Приложений: ${members.size}" + if (marked > 0) " · отмечено $marked" else "",
                            style = MaterialTheme.typography.bodySmall,
                            color = if (marked > 0) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    // Первые значки раздела подсказывают, что внутри.
                    if (!expanded) Row(horizontalArrangement = Arrangement.spacedBy((-8).dp)) { members.take(3).forEach { AppIcon(it.pkg, it.label, 26.dp) } }
                }) {
                    Column(Modifier.padding(start = 4.dp, end = 4.dp, bottom = 8.dp)) { members.chunked(COLUMNS).forEach { AppRow(it, chosen, ::toggle) } }
                }
            }
        }
        SheetFooter {
            if (chosen.isNotEmpty()) Text("Выбрано: ${chosen.size}", Modifier.padding(horizontal = 2.dp),
                style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            val button = Modifier.fillMaxWidth().heightIn(min = 48.dp)
            val shape = RoundedCornerShape(14.dp)
            when {
                chosen.isEmpty() -> Button(onClick = {}, enabled = false, modifier = button, shape = shape) { Text("Отметьте приложения") }
                intoCard != null -> Button(onClick = { onAdd(chosen, true) }, modifier = button, shape = shape) {
                    Text("Добавить в карточку · ${chosen.size}")
                }
                chosen.size == 1 -> Button(onClick = { onAdd(chosen, false) }, modifier = button, shape = shape) {
                    Text("Добавить и выбрать серверы")
                }
                else -> {
                    Button(onClick = { onAdd(chosen, true) }, modifier = button, shape = shape, contentPadding = PaddingValues(horizontal = 12.dp)) {
                        AppStack(chosen.map { AppRef(it.pkg, it.label) }, 28.dp, 4)
                        Spacer(Modifier.width(8.dp))
                        Text("Одной карточкой")
                    }
                    OutlinedButton(onClick = { onAdd(chosen, false) }, modifier = button, shape = shape) { Text("По отдельности: ${chosen.size}") }
                }
            }
        }
    }
}

@Composable
private fun AppRow(row: List<LaunchApp>, chosen: List<LaunchApp>, onToggle: (LaunchApp) -> Unit) {
    Row(Modifier.fillMaxWidth()) {
        row.forEach { app ->
            val on = chosen.any { it.pkg == app.pkg }
            Column(Modifier.weight(1f).padding(2.dp).clip(RoundedCornerShape(14.dp)).background(if (on) MaterialTheme.colorScheme.primaryContainer else Color.Transparent)
                .toggleable(on, role = Role.Checkbox) { onToggle(app) }.padding(vertical = 8.dp, horizontal = 2.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Box {
                    AppIcon(app.pkg, app.label, 46.dp)
                    if (on) Box(Modifier.align(Alignment.TopEnd).size(18.dp).clip(CircleShape).background(MaterialTheme.colorScheme.primary)
                        .border(1.dp, MaterialTheme.colorScheme.surface, CircleShape), contentAlignment = Alignment.Center) {
                        Icon(Icons.Rounded.Check, null, Modifier.size(13.dp), tint = MaterialTheme.colorScheme.onPrimary)
                    }
                }
                Spacer(Modifier.height(4.dp))
                Text(app.label, style = MaterialTheme.typography.labelSmall, textAlign = TextAlign.Center, maxLines = 2, minLines = 2,
                    overflow = TextOverflow.Ellipsis, color = if (on) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurface)
            }
        }
        repeat(COLUMNS - row.size) { Spacer(Modifier.weight(1f)) }
    }
}
