package ms.contour.scope.arch

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Правила зависимостей между пакетами верхнего уровня (`root` — корневой Java-пакет).
 * Списки известных нарушений (baseline) могут только сокращаться: после исправления строку нужно удалить.
 * App.kt — место сборки приложения и из подсчёта связей исключён.
 */
class ArchitectureTest {
    private companion object {
        /** Каталог модуля и разрешённые ему зависимости от других модулей проекта. */
        val MODULES = mapOf(
            "core/common" to emptySet(), "core/network" to emptySet(), "core/storage" to emptySet(),
            "core/ui" to setOf(":core:common")
        )
    }

    /** Взаимные зависимости: число файлов в каждую сторону, больше стать не может. */
    private val knownCycles = mapOf(
        "data<->root" to Pair(3, 1),
        "keys<->root" to Pair(4, 2),
        "radio<->satellite" to Pair(2, 1),
        "root<->tv" to Pair(1, 4),
        "root<->uce" to Pair(9, 7),
        "root<->vpn" to Pair(2, 7)
    )

    /** Прямые сетевые вызовы вне пакета network; причины — в docs/arch/stage-3-report.md. */
    private val directNetwork = setOf(
        "CameraClient.java",
        "DishFeeds.kt",
        "DnsAnalyzer.java",
        "DpiDns.kt",
        "KeyHub.kt",
        "OnlineCells.kt",
        "Protocols.kt",
        "ProviderApiClient.java",
        "RouterApiClient.java",
        "SingBoxValidator.kt",
        "SurveyHistory.kt",
        "ToolRoutes.kt",
        "Tunnel.kt"
    )

    /** Файлы длиннее 800 строк; причины — в docs/arch/stage-3-report.md. */
    private val largeFiles = mapOf(
        "AppRouteService.kt" to 827,
        "HostsVpnService.java" to 875,
        "IpDataStore.java" to 808,
        "KeyHubScreen.kt" to 1127,
        "ScannerEngine.java" to 1050,
        "VpnScreen.kt" to 1095,
        "WebClientActivity.java" to 1165
    )

    /** Нижние слои: от каких пакетов проекта им разрешено зависеть. */
    private val leafLayers = mapOf(
        "core" to emptySet<String>(), "nav" to setOf("core"), "design" to setOf("core"), "network" to setOf("core"), "storage" to setOf("core")
    )

    private val moduleDependencies get() = MODULES

    private class Source(val name: String, val top: String, val text: String, val lines: Int)

    private val sources: List<Source> by lazy {
        (listOf("src") + moduleDependencies.keys.map { "../$it/src" }).flatMap { listOf("$it/main/java/ms", "$it/main/kotlin/ms") }.flatMap { root ->
            File(root).walkTopDown().filter { it.extension == "kt" || it.extension == "java" }.map { file ->
                val raw = file.readText()
                val pkg = Regex("""(?m)^package\s+([\w.]+)""").find(raw)!!.groupValues[1]
                val code = raw.replace(Regex("""(?s)/\*.*?\*/"""), "").lines()
                    .filterNot { it.trim().startsWith("//") || it.startsWith("package ") }.joinToString("\n")
                    .replace(Regex("\"[^\"\n]*\""), "\"\"")
                Source(file.name, if (pkg == "ms.contour.scope") "root" else pkg.removePrefix("ms.contour.scope.").substringBefore('.'),
                    code, raw.count { it == '\n' })
            }.toList()
        }
    }

    private val edges: Map<Pair<String, String>, Set<String>> by lazy {
        val result = HashMap<Pair<String, String>, MutableSet<String>>()
        val reference = Regex("""\bms\.contour\.scope\.(\w+)""")
        for (s in sources) if (s.name != "App.kt") for (m in reference.findAll(s.text)) {
            val segment = m.groupValues[1]
            if (segment == "R" || segment == "BuildConfig") continue
            val target = if (segment.first().isLowerCase()) segment else "root"
            if (target != s.top) result.getOrPut(s.top to target) { HashSet() }.add(s.name)
        }
        result
    }

    @Test fun modulesDependOnlyAsAllowed() {
        val reference = Regex("""project\("(:[^"]+)"\)""")
        for ((module, allowed) in moduleDependencies) {
            val script = File("../$module/build.gradle.kts")
            assertTrue("нет $script", script.isFile)
            assertEquals(module, allowed, reference.findAll(script.readText()).map { it.groupValues[1] }.toSet())
        }
    }

    @Test fun sourcesAreFound() = assertTrue(sources.size > 200)

    @Test fun onlyTheShellKnowsTheShell() {
        assertEquals(emptyList<String>(), edges.filterKeys { it.second == "ui" }.map { "${it.key.first}: ${it.value.sorted()}" })
    }

    @Test fun leafLayersStayClean() {
        val broken = edges.filterKeys { key -> leafLayers[key.first]?.let { key.second !in it } == true }
        assertEquals(emptyMap<Pair<String, String>, Set<String>>(), broken)
    }

    @Test fun vpnDoesNotDependOnItsUsers() {
        val broken = edges.keys.filter { it.first == "vpn" && it.second != "root" && it.second != "core" && it.second != "network" && it.second != "storage" && it.second != "design" }
        assertEquals(emptyList<Pair<String, String>>(), broken)
    }

    @Test fun cyclesOnlyShrink() {
        val actual = edges.keys.filter { (a, b) -> a < b && (b to a) in edges }.associate { (a, b) ->
            "$a<->$b" to Pair(edges.getValue(a to b).size, edges.getValue(b to a).size)
        }
        assertEquals("новые или исчезнувшие циклы — обновите baseline только в сторону сокращения", knownCycles.keys, actual.keys)
        for ((name, size) in actual) {
            val limit = knownCycles.getValue(name)
            assertTrue("$name вырос: $size > $limit", size.first <= limit.first && size.second <= limit.second)
        }
    }

    @Test fun directNetworkCallsOnlyShrink() {
        val actual = sources.filter { it.top != "network" && "openConnection(" in it.text }.map { it.name }.toSet()
        assertEquals(directNetwork, actual)
    }

    @Test fun largeFilesOnlyShrink() {
        val actual = sources.filter { it.lines > 800 }.associate { it.name to it.lines }
        assertEquals(largeFiles.keys, actual.keys)
        for ((name, lines) in actual) assertTrue("$name вырос: $lines", lines <= largeFiles.getValue(name))
    }

    @Test fun screenAddressesExist() {
        for (name in listOf(ms.contour.scope.core.Screens.TOOL_ACTIVITY, ms.contour.scope.core.Screens.WEB_CLIENT, "ms.contour.scope.client.ClientActivity"))
            Class.forName(name, false, javaClass.classLoader)
    }
}
