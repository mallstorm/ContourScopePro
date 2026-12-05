package ms.contour.scope.uce

import android.content.Context
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import ms.contour.scope.HostsVpnService
import ms.contour.scope.XrayProfileStore
import ms.contour.scope.design.toast
import ms.contour.scope.vpn.VpnRotation
import ms.contour.scope.vpn.VpnSettings

/** Old settings are a source for an explicit, per-card copy. No scope or tunnel is re-enabled. */
internal data class RetiredProfile(
    val targets: Set<String>, val excluded: Boolean, val knownServers: List<Long>, val oldServerCount: Int,
    val rotationMinutes: Int, val direct: List<String>, val tunnel: List<String>, val blocked: List<String>, val highlights: List<String>
) {
    val hasRules get() = direct.isNotEmpty() || tunnel.isNotEmpty() || blocked.isNotEmpty() || highlights.isNotEmpty()
    fun copyInto(card: AppRoute): AppRoute {
        val importChain = !card.assigned && knownServers.isNotEmpty()
        val routed = if (importChain) card.withChain(knownServers.take(1 + AppReserve.BACKUPS))
            .copy(rotateMinutes = if (knownServers.size > 1) rotationMinutes else 0) else card
        val directDomains = AppRoutes.parseSites(direct.joinToString("\n"))
        val canAddDirect = routed.serverId > 0 && (routed.sites.isEmpty() || routed.siteServer == AppRoutes.DIRECT)
        // Preserve a separate explicit "through server" rule even when the old default was a server.
        // Do not change a configured card's current exception target or its routing decisions.
        val excepted = if (canAddDirect && directDomains.isNotEmpty())
            routed.copy(sites = (routed.sites + directDomains).distinct().take(AppRoutes.MAX_SITES), siteServer = AppRoutes.DIRECT)
        else routed
        val blocks = AppRoutes.parseBlocked(blocked.joinToString("\n"))
        return excepted.copy(blocked = (excepted.blocked + blocks).distinct().take(AppRoutes.MAX_SITES))
    }
}

private fun readRetiredProfile(context: Context, engine: UceEngine): RetiredProfile {
    val store = XrayProfileStore(context)
    val configured = store.profiles()
    val active = store.info().id
    val oldIds = (listOf(active) + VpnRotation.pool(context) + configured.map { it.id })
        .filter { it.isNotEmpty() }.distinct()
    val servers = oldIds.associateWith { id ->
        Migration.parseOwnProfile(store.raw(id))?.let { engine.db.idOf(it.fingerprint) }
            ?.let(engine::server)?.takeIf { !it.blocked && AppRoutes.usable(it) }?.id
    }
    val prefs = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE)
    val desired = prefs.getString("desiredMode", "").orEmpty()
    val singSelected = if (desired == HostsVpnService.MODE_SINGBOX) {
        val id = prefs.getString(HostsVpnService.EXTRA_SINGBOX_ID, "").orEmpty()
        if (id.isEmpty()) null else ms.contour.scope.keys.KeyStore.load(context).firstOrNull { it.id == id }
            ?.let { Migration.parseOwnProfile(it.link) }?.let { engine.db.idOf(it.fingerprint) }
            ?.let(engine::server)?.takeIf { !it.blocked && AppRoutes.usable(it) }?.id
    } else null
    val pool = if (desired == HostsVpnService.MODE_SINGBOX) listOfNotNull(singSelected)
    else (listOfNotNull(servers[active]) +
        if (VpnRotation.enabled(context)) VpnRotation.pool(context).mapNotNull { servers[it] } else emptyList()).distinct()
    val rules = VpnSettings.splitRules(context)
    return RetiredProfile(VpnSettings.targetApps(context), VpnSettings.targetsExcluded(context), pool,
        oldIds.size + if (singSelected == null) 0 else 1,
        if (VpnRotation.enabled(context)) (VpnRotation.intervalMin(context).takeIf { it in AppRoutes.ROTATE_CHOICES } ?: 0) else 0,
        rules.filter { it.second }.map { it.first }, rules.filterNot { it.second }.map { it.first },
        VpnSettings.blockedHosts(context), VpnSettings.highlightedHosts(context))
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun RetiredProfilePanel(engine: UceEngine, cards: List<AppRoute>, apps: List<LaunchApp>,
                                 onDismiss: () -> Unit, onSave: (List<AppRoute>) -> Unit) {
    val context = LocalContext.current
    val old by produceState<Result<RetiredProfile>?>(null, engine) {
        value = withContext(Dispatchers.IO) { runCatching { readRetiredProfile(context, engine) } }
    }
    ModalBottomSheet(onDismissRequest = onDismiss) {
        Column(Modifier.fillMaxWidth().fillMaxHeight(.78f).verticalScroll(rememberScrollState())
            .padding(start = 16.dp, end = 16.dp, bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Настройки прежнего подключения", style = MaterialTheme.typography.titleLarge)
            if (old == null) LinearProgressIndicator(Modifier.fillMaxWidth())
            else if (old?.isFailure == true) Text("Не удалось прочитать прежние настройки. Исходные данные сохранены.")
            old?.getOrNull()?.let { saved ->
                val used = cards.flatMap { it.packages }.toSet()
                val labels = apps.associateBy { it.pkg }
                val notInCards = saved.targets.filter { !saved.excluded && it !in used && it in labels }
                    .sorted().map { AppRef(it, labels.getValue(it).label) }
                Text("Совместимые серверы доступны во вкладке «Серверы». Копирование меняет только выбранную карточку и не включает VPN.")
                if (saved.targets.isNotEmpty()) Text(
                    if (saved.excluded) "В прежнем профиле было исключено: ${saved.targets.size}. Этот фильтр не применяется ко всему телефону."
                    else "Прежний список: ${saved.targets.size} · ещё не в карточках: ${notInCards.size}")
                if (saved.hasRules) Text("Переносятся совместимые правила «напрямую» и блокировки доменов и IP. Текущий отдельный сервер для сайтов не заменяется. Остальные правила можно скопировать и проверить вручную.",
                    style = MaterialTheme.typography.bodySmall)
                if (saved.rotationMinutes > 0) Text("Прежний интервал автосмены: ${saved.rotationMinutes} мин. Он используется при переносе пула в ненастроенную карточку.")
                if (notInCards.isNotEmpty()) FilledTonalButton(onClick = {
                    val created = AppRoutes.newCards(cards, notInCards, together = true).map {
                        saved.copyInto(it).copy(enabled = false)
                    }
                    onSave(cards + created); onDismiss()
                    toast(context, "Карточка создана выключенной. Проверьте её и включите вручную")
                }) { Text("Создать выключенную карточку из прежнего списка") }
                cards.filter { saved.copyInto(it) != it }.forEach { card ->
                    OutlinedButton(onClick = {
                        onSave(cards.map { if (it.id == card.id) saved.copyInto(it) else it }); onDismiss()
                        toast(context, "Скопировано в карточку. Проверьте настройки перед применением")
                    }) { Text("Скопировать в «${card.title}»") }
                }
                if (saved.hasRules) TextButton(onClick = {
                    val text = listOf("Напрямую" to saved.direct, "Через сервер" to saved.tunnel, "Блокировать" to saved.blocked, "Отмечать" to saved.highlights)
                        .filter { it.second.isNotEmpty() }.joinToString("\n\n") { (label, values) -> "$label:\n" + values.joinToString("\n") }
                    ms.contour.scope.design.copyText(context, text, "Прежние правила скопированы")
                }) { Text("Скопировать все прежние правила сайтов") }
                if (saved.oldServerCount > 0) Text("Исходные конфигурации остались на устройстве. Редкие форматы, которые карточки не поддерживают, можно экспортировать из меню «Свои адреса · Hosts → Системный hosts → Действия с профилем».",
                    style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}
