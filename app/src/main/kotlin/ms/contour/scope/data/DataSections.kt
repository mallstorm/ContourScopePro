package ms.contour.scope.data

/** Categories derive exclusively from stored user data; installed tools/default sources are not data. */
internal enum class DataSection(val title: String, val type: String? = null) {
    SITES("Сайты", "SEO"), NETWORK("Сеть", "IP"), TV("ТВ", "IPTV"),
    ROUTING("Маршрутизация"), DNS("Smart DNS"), DPI("DPI"), RADIO("Радио"), IP_DATABASE("IP-базы"),
    CAPTURES("Дампы"), REPORTS("Отчёты")
}

internal data class DataLink(val label: String, val count: Long, val route: String, val tab: Int = 0, val detail: String = "")
internal data class DataGroup(
    val section: DataSection,
    val projects: Int = 0,
    val results: Int = 0,
    val reports: Int = 0,
    val links: List<DataLink> = emptyList()
) {
    val storedLinks get() = links.filter { it.count > 0 }
    val populated get() = projects > 0 || results > 0 || reports > 0 || storedLinks.isNotEmpty()
    val views: List<DataView> get() = buildList {
        if (projects > 0) add(DataView.PROJECTS)
        if (results > 0) add(DataView.RESULTS)
        if (storedLinks.isNotEmpty()) add(DataView.COLLECTIONS)
        if (reports > 0) add(DataView.REPORTS)
    }
}

internal enum class DataView(val title: String) {
    PROJECTS("Объекты"), RESULTS("Результаты"), COLLECTIONS("Сохранённое"), REPORTS("Файлы")
}

internal fun populatedDataGroups(groups: List<DataGroup>) = groups.filter { it.populated }
internal fun preferredDataGroup(groups: List<DataGroup>, requested: DataSection?, startTab: Int): DataGroup? {
    val visible = populatedDataGroups(groups)
    return visible.firstOrNull { it.section == requested }
        ?: visible.firstOrNull { startTab == 2 && it.section == DataSection.REPORTS }
        ?: visible.firstOrNull { startTab == 1 && it.results > 0 }
        ?: visible.firstOrNull()
}

internal fun preferredDataView(group: DataGroup, requested: DataView?, startTab: Int): DataView =
    requested?.takeIf { it in group.views }
        ?: DataView.RESULTS.takeIf { startTab == 1 && it in group.views }
        ?: group.views.first()
