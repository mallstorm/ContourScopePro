package ms.contour.scope.data

import android.content.Context
import android.os.Environment
import ms.contour.scope.tv.TvRecorder
import java.io.File
import java.nio.file.Files
import java.nio.file.LinkOption
import java.nio.file.Path
import java.nio.file.attribute.BasicFileAttributes

/** Read-only by default. Only explicitly selected, old and unchanged IPTV files may be removed. */
internal object LocalStorage {
    private const val MIN_RECORDING_AGE_MS = 24 * 60 * 60 * 1000L
    private const val MAX_RECORDINGS = 100
    private const val MAX_ENTRIES = 30_000
    private const val MAX_DEPTH = 16

    data class Category(val name: String, val bytes: Long, val files: Int, val partial: Boolean)
    data class Recording(val root: File, val name: String, val bytes: Long, val modified: Long, val key: String?) {
        val id: String get() = File(root, name).path
    }
    data class Snapshot(val categories: List<Category>, val recordings: List<Recording>, val recordingListLimited: Boolean) {
        val visibleBytes: Long get() = categories.sumOf { it.bytes }
    }
    data class Removal(val deleted: Int, val skipped: Int)

    private fun tvRoots(context: Context): List<File> = listOfNotNull(
        File(context.filesDir, "Записи ТВ"),
        context.getExternalFilesDir(Environment.DIRECTORY_MOVIES)?.let { File(it, "Записи ТВ") }
    ).distinctBy { it.absolutePath }

    fun inspect(context: Context, now: Long = System.currentTimeMillis()): Snapshot {
        val dataDir = File(context.applicationInfo.dataDir)
        val tv = tvRoots(context)
        val sections = listOf(
            "Записи ТВ" to tv,
            "Сетевые дампы" to listOf(File(context.filesDir, "captures")),
            "Загруженные IP-базы" to listOf(File(context.filesDir, "ip-intelligence")),
            "Базы и история приложения" to listOf(File(dataDir, "databases")),
            "Данные встроенного браузера" to listOf(File(dataDir, "app_webview")),
            "Кэш приложения" to listOf(context.cacheDir, context.codeCacheDir),
            "Журналы диагностики" to listOf(File(context.filesDir, "diagnostics")),
            "Модели распознавания ТВ" to listOf(File(context.filesDir, "tesseract"))
        )
        val categories = sections.map { (name, roots) ->
            var bytes = 0L; var files = 0
            val walk = walk(roots) { _, attrs -> bytes += attrs.size(); files++ }
            Category(name, bytes, files, walk)
        }
        val eligible = ArrayList<Recording>()
        val limited = walk(tv) { path, _ ->
            val file = path.toFile()
            tv.firstOrNull { it.absoluteFile == file.parentFile?.absoluteFile }?.let { root ->
                snapshotRecording(root, file.name, now)?.takeUnless { TvRecorder.isProtectedFile(file) }?.let(eligible::add)
            }
        }
        return Snapshot(categories, eligible.sortedByDescending { it.modified }.take(MAX_RECORDINGS), limited || eligible.size > MAX_RECORDINGS)
    }

    private fun read(path: Path): BasicFileAttributes? =
        if (Files.notExists(path, LinkOption.NOFOLLOW_LINKS)) null
        else Files.readAttributes(path, BasicFileAttributes::class.java, LinkOption.NOFOLLOW_LINKS)

    /** Bound expensive directory work and make partial results visible instead of showing invented totals. */
    private fun walk(roots: List<File>, accept: (Path, BasicFileAttributes) -> Unit): Boolean {
        var seen = 0
        var partial = false
        fun visit(path: Path, depth: Int) {
            if (seen >= MAX_ENTRIES || depth > MAX_DEPTH) { partial = true; return }
            seen++
            try {
                val attrs = read(path) ?: return
                when {
                    attrs.isRegularFile -> accept(path, attrs)
                    attrs.isDirectory -> Files.newDirectoryStream(path).use { stream ->
                        for (child in stream) {
                            if (seen >= MAX_ENTRIES) { partial = true; break }
                            visit(child, depth + 1)
                        }
                    }
                }
            } catch (_: Exception) { partial = true }
        }
        roots.forEach { visit(it.toPath(), 0) }
        return partial
    }

    internal fun snapshotRecording(root: File, name: String, now: Long): Recording? {
        if (!name.endsWith(".ts", ignoreCase = true) || name.any { it == '/' || it == '\\' } || name.startsWith(".")) return null
        return runCatching {
            val file = File(root, name)
            if (read(root.toPath())?.isDirectory != true || file.canonicalFile != File(root.canonicalFile, name))
                return@runCatching null
            val attrs = read(file.toPath()) ?: return@runCatching null
            val modified = attrs.lastModifiedTime().toMillis()
            if (!attrs.isRegularFile || modified <= 0 || modified > now || now - modified < MIN_RECORDING_AGE_MS)
                return@runCatching null
            Recording(root, name, attrs.size(), modified, attrs.fileKey()?.toString())
        }.getOrNull()
    }

    fun remove(context: Context, selected: Collection<Recording>, now: Long = System.currentTimeMillis()): Removal =
        removeChecked(tvRoots(context), selected, now, TvRecorder::isProtectedFile)

    internal fun removeChecked(roots: List<File>, selected: Collection<Recording>, now: Long,
                               protected: (File) -> Boolean): Removal {
        val candidates = selected.distinctBy { it.id }.take(MAX_RECORDINGS)
        var deleted = 0
        for (old in candidates) {
            val file = File(old.root, old.name)
            if (old.root !in roots || protected(file) || snapshotRecording(old.root, old.name, now) != old) continue
            if (runCatching { Files.deleteIfExists(file.toPath()) }.getOrDefault(false)) deleted++
        }
        return Removal(deleted, candidates.size - deleted)
    }
}
