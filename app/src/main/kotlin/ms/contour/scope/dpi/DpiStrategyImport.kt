package ms.contour.scope.dpi

/** User-provided command lines, not scripts. Never execute via a shell. */
object DpiStrategyImport {
    const val MAX_BYTES = 128 * 1024
    const val MAX_LINES = 256
    data class Parsed(val lines: List<String>, val duplicates: Int)

    fun parse(text: String): Parsed {
        require(text.toByteArray(Charsets.UTF_8).size <= MAX_BYTES) { "Не больше 128 КиБ команд" }
        val candidates = text.removePrefix("\uFEFF").lineSequence().map { it.trim() }
            .filter { it.isNotEmpty() && !it.startsWith("#") }.toList()
        require(candidates.isNotEmpty()) { "Введите хотя бы одну стратегию" }
        require(candidates.size <= MAX_LINES) { "Не больше $MAX_LINES строк стратегий" }
        for ((index, line) in candidates.withIndex()) {
            require(line.length <= 2048 && line.none { it.code < 32 && it != '\t' || it.code == 127 }) {
                "Строка ${index + 1}: слишком длинная или содержит управляющие символы"
            }
            require(!line.contains("{list:")) { "Строка ${index + 1}: ссылки на внешние списки не поддерживаются" }
            require(DpiArgs.looksValid(line) == null) { "Строка ${index + 1}: ожидаются ключи byedpi, а не команда запуска" }
            val checked = DpiArgs.sanitize(DpiArgs.split(line.replace("{sni}", "example.com")))
            require(checked.removed.isEmpty()) { "Строка ${index + 1}: адрес, порт и служебные ключи задаёт приложение" }
        }
        val unique = candidates.distinct()
        return Parsed(unique, candidates.size - unique.size)
    }
}
