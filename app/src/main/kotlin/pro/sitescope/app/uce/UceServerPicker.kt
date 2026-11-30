package pro.sitescope.app.uce

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import pro.sitescope.app.ui.BigField
import pro.sitescope.app.ui.SoftCard
import pro.sitescope.app.ui.toast

private const val PICK_PAGE = 100
private val PICK_CATEGORIES = listOf(Category.WORKING, Category.ALL, Category.FAVORITE, Category.VPN, Category.SOCKS5, Category.HTTP)

/**
 * Вкладка «Серверы» в режиме выбора для карточки приложения: отмечается один или несколько серверов,
 * первый отмеченный — основной. Показываются только годные приложениям ([AppRoutes.usable]).
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ServerPicker(engine: UceEngine, pkg: String, forSites: Boolean, onClose: () -> Unit) {
    val card = remember { AppRoutes.load(engine.db).firstOrNull { it.pkg == pkg } }
    if (card == null) { LaunchedEffect(Unit) { onClose() }; return }
    val limit = if (forSites) 1 else 1 + AppReserve.BACKUPS
    var chosen by rememberSaveable { mutableStateOf((if (forSites) listOf(card.siteServer) else card.chain()).filter { it > 0 }.toLongArray()) }
    var rotate by rememberSaveable { mutableIntStateOf(card.rotateMinutes) }
    var reserve by rememberSaveable { mutableStateOf(card.autoReserve) }
    var anyCountry by rememberSaveable { mutableStateOf(card.anyCountry) }
    var category by rememberSaveable { mutableStateOf(Category.WORKING) }
    var sort by rememberSaveable { mutableStateOf(SortOrder.SCORE) }
    var search by rememberSaveable { mutableStateOf("") }
    var page by rememberSaveable { mutableIntStateOf(0) }
    var importing by remember { mutableStateOf(false) }
    val scan by engine.scan.collectAsState()

    val total by engine.query(0, category, search) { db.count(category, search, forApps = true) }
    val servers by engine.query(emptyList<ServerRecord>(), category, sort, search, page) {
        db.page(category, search, sort, PICK_PAGE, page * PICK_PAGE, forApps = true)
    }
    // Отмеченные видны и тогда, когда текущий фильтр их не показывает.
    val picked by engine.query(emptyMap<Long, ServerRecord>(), chosen.toList()) { chosen.toList().mapNotNull { server(it) }.associateBy { it.id } }
    val pages = maxOf(1, (total + PICK_PAGE - 1) / PICK_PAGE)
    LaunchedEffect(pages) { if (total > 0 && page >= pages) page = pages - 1 }
    val list = rememberLazyListState()
    LaunchedEffect(category, sort, search, page) { list.scrollToItem(0) }

    fun toggle(id: Long) {
        chosen = when {
            id in chosen -> chosen.filter { it != id }.toLongArray()
            limit == 1 -> longArrayOf(id)
            chosen.size >= limit -> { toast(engine.context, "Не больше $limit серверов"); chosen }
            else -> chosen + id
        }
    }

    fun apply() {
        val ids = chosen.toList()
        val next = AppRoutes.load(engine.db).map {
            when {
                it.pkg != pkg -> it
                forSites -> it.copy(siteServer = ids.firstOrNull() ?: 0)
                else -> it.withChain(ids).copy(rotateMinutes = if (ids.size > 1) rotate else 0, autoReserve = reserve, anyCountry = anyCountry)
            }
        }
        AppRoutes.save(engine.db, next)
        onClose()
    }

    Column(Modifier.fillMaxSize().padding(horizontal = 12.dp, vertical = 6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Text(if (forSites) "Сервер для сайтов «${card.label}»" else "Отметьте серверы для «${card.label}»",
            style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
        ChipRow { PICK_CATEGORIES.forEach { c -> Chip(c.title, category == c) { category = c; page = 0 } } }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            BigField(search, { search = it; page = 0 }, "Адрес, имя, страна", Modifier.weight(1f), keyboard = androidx.compose.ui.text.input.KeyboardType.Text)
            SortButton(sort) { sort = it; page = 0 }
            IconButton(onClick = { importing = true }) { Icon(Icons.Rounded.FileDownload, "Добавить свой сервер") }
        }
        SoftCard(Modifier.weight(1f), padding = 0.dp) {
            Text("Подходят приложениям: $total. Прокси — только прошедшие HTTPS", Modifier.padding(horizontal = 12.dp, vertical = 6.dp),
                style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            HorizontalDivider()
            if (servers.isEmpty()) Text(if (total == 0) "Здесь пусто. Выберите «Все», проверьте базу в сканере или добавьте свой сервер." else "Загрузка…",
                Modifier.padding(16.dp))
            else LazyColumn(Modifier.fillMaxSize(), state = list) {
                items(servers, key = { it.id }) { s ->
                    ServerRow(s, s.id in chosen, { toggle(s.id) }) { toggle(s.id) }
                    HorizontalDivider(color = MaterialTheme.colorScheme.surfaceContainerHigh)
                }
            }
        }
        if (pages > 1) Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = { page-- }, enabled = page > 0, modifier = Modifier.size(32.dp)) { Icon(Icons.Rounded.ChevronLeft, "Предыдущая страница") }
            Text("Страница ${page + 1} из $pages", Modifier.weight(1f), textAlign = TextAlign.Center, style = MaterialTheme.typography.labelLarge)
            IconButton(onClick = { page++ }, enabled = page + 1 < pages, modifier = Modifier.size(32.dp)) { Icon(Icons.Rounded.ChevronRight, "Следующая страница") }
        }
        SoftCard(padding = 8.dp) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(if (chosen.isEmpty()) "Ничего не отмечено" else if (forSites) "Отмечен сервер" else "Отмечено ${chosen.size} · первый — основной",
                    Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
                if (chosen.isNotEmpty()) TextButton(enabled = !scan.running, onClick = {
                    if (!engine.recheck(chosen)) toast(engine.context, "Дождитесь окончания проверки в сканере")
                }) { Text(if (scan.running) "Идёт проверка" else "Проверить") }
            }
            if (chosen.isNotEmpty()) ChipRow {
                chosen.forEachIndexed { i, id ->
                    val s = picked[id]
                    val unfit = s != null && !AppRoutes.usable(s)
                    InputChip(selected = !unfit, onClick = { toggle(id) },
                        label = { Text("${i + 1}. " + (s?.let { "${flag(it.country)} ${it.endpoint}" } ?: "удалён из базы") + if (unfit) " · не годится" else "", maxLines = 1) },
                        trailingIcon = { Icon(Icons.Rounded.Close, "Убрать", Modifier.size(16.dp)) })
                }
            }
            if (!forSites && chosen.size > 1) {
                ChipRow { AppRoutes.ROTATE_CHOICES.forEach { m ->
                    Chip(if (m == 0) "Смена при сбое" else if (m < 60) "$m мин" else "${m / 60} ч", rotate == m) { rotate = m }
                } }
                if (rotate > 0) Text("При каждой смене соединения всех карточек ненадолго обрываются", style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (!forSites) ChipRow {
                Chip("Общий резерв, если все откажут", reserve) { reserve = !reserve }
                if (reserve) Chip("Любая страна", anyCountry) { anyCountry = !anyCountry }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = onClose, modifier = Modifier.weight(1f)) { Text("Отмена") }
                Button(onClick = { apply() }, enabled = chosen.isNotEmpty(), modifier = Modifier.weight(1f)) { Text("Применить") }
            }
        }
    }
    if (importing) ImportDialog(engine) { importing = false }
}
