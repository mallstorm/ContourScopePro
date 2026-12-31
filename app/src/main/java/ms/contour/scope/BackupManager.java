package ms.contour.scope;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.database.sqlite.SQLiteDatabase;
import ms.contour.scope.tv.TvStore;

import org.json.JSONArray;
import org.json.JSONObject;
import org.json.JSONTokener;

import java.io.BufferedReader;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/** Portable, versioned backup for user-created non-secret application data. */
public final class BackupManager {
    public static final int SCHEMA_VERSION = 15;
    private static final long MAX_IMPORT_BYTES = 64L * 1024L * 1024L;
    private static final String TOOL_ROUTES = ms.contour.scope.data.RestoredState.TOOL_ROUTES_PREFS;
    private static final List<String> PREF_FILES = Arrays.asList(
        "contour_data_v1",
        "contour_iptv",
        "ip_intelligence",
        "connection_profiles",
        "protocol_router_preferences",
        ConnectionSessionStore.PREFS,
        DeviceInventoryStore.PREFS,
        SettingsStore.PREFS,
        "site_monitor",
        "ip_recent",
        "wake_on_lan",
        "speed_test","anon_net","dpi_bypass",
        "tv_mask",
        "net_monitor",
        "vpn_settings", "radio-options", "radio-widget", "dish-install", TOOL_ROUTES
    );

    private BackupManager() { }

    public static String suggestedFileName() {
        return "ContourScopePro-backup-" + new SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(new Date()) + ".json";
    }

    public static JSONObject createBackup(Context context) throws Exception {
        JSONObject root = new JSONObject();
        root.put("format", "ContourScopeProBackup");
        root.put("schemaVersion", SCHEMA_VERSION);
        root.put("createdAt", System.currentTimeMillis());
        root.put("package", context.getPackageName());
        root.put("appVersion", context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName);
        root.put("secretsIncluded", false);
        root.put("note", "Credentials in URLs and known token fields are redacted. Protected credentials, server keys and subscription URLs, downloaded GeoIP databases, packet captures and TV recordings are excluded. Portable disabled app cards and catalogue metadata are included. Re-enter credentials and reassign server routes after restoring.");
        root.put("database", AppDatabase.get(context).exportPortable());
        root.put("tv", TvStore.INSTANCE.exportState(context));
        root.put("field", ms.contour.scope.radio.FieldBackup.exportState(context));
        root.put("routing", new JSONObject().put("cards", ms.contour.scope.data.RestoredState.exportRouteCards(context))
            .put("catalogue", GeneralVpnBackup.export(context)));

        JSONObject prefsRoot = new JSONObject();
        for (String file : PREF_FILES) {
            SharedPreferences prefs = context.getSharedPreferences(file, Context.MODE_PRIVATE);
            JSONObject values = new JSONObject();
            for (Map.Entry<String, ?> entry : prefs.getAll().entrySet()) {
                if (TOOL_ROUTES.equals(file) && !ms.contour.scope.data.RestoredState.validToolRoute(entry.getKey(), entry.getValue())) continue;
                if ("contour_data_v1".equals(file) && ("active_scan_v2".equals(entry.getKey()) || "audits".equals(entry.getKey()) || "projects".equals(entry.getKey()) || "scan_sessions".equals(entry.getKey()) || "iptv_history".equals(entry.getKey()))) continue;
                if (ConnectionProfileStore.PREFS.equals(file) && "profiles_json".equals(entry.getKey())) continue;
                if (ConnectionSessionStore.PREFS.equals(file) && "events_json".equals(entry.getKey())) continue;
                if ("dpi_bypass".equals(file) && "autostart".equals(entry.getKey())) continue;
                if ("vpn_settings".equals(file) && "basic_upstream".equals(entry.getKey())) continue;   // может содержать адрес с логином
                if (DeviceInventoryStore.PREFS.equals(file) && ("snapshots_json".equals(entry.getKey()) || "aliases_json".equals(entry.getKey()))) continue;
                values.put(entry.getKey(), encodeValue(entry.getValue()));
            }
            prefsRoot.put(file, values);
        }
        root.put("preferences", prefsRoot);
        JSONObject db = root.getJSONObject("database");
        JSONObject tv = root.getJSONObject("tv");
        JSONObject summary = new JSONObject();
        for (String section : Arrays.asList("projects", "audits", "scans", "inventorySnapshots", "hostsProfiles", "connectionEvents")) {
            summary.put(section, itemCount(db, section));
        }
        summary.put("iptvSnapshots", itemCount(db, "iptvHistory"));
        summary.put("iptvChannels", itemCount(tv, "channels"));
        summary.put("connections", itemCount(db, "connectionProfiles"));
        root.put("summary", summary);
        return BackupSanitizer.clean(root);
    }

    /** One immutable payload for both preview and save. No temporary file or second snapshot. */
    public static final class PreparedBackup {
        private final byte[] bytes;
        private final String preview;

        private PreparedBackup(byte[] bytes, String preview) {
            this.bytes = bytes;
            this.preview = preview;
        }

        public long getSizeBytes() { return bytes.length; }
        public String getPreview() { return preview; }

        public void saveTo(Context context, Uri uri) throws IOException {
            // Explicit truncation: not every document provider truncates in "w" mode.
            try (OutputStream output = context.getContentResolver().openOutputStream(uri, "wt")) {
                if (output == null) throw new IOException("Не удалось открыть файл для записи");
                writeTo(output);
            }
        }

        void writeTo(OutputStream output) throws IOException { output.write(bytes); }
    }

    public static PreparedBackup prepareExport(Context context) throws Exception {
        JSONObject snapshot = createBackup(context);
        validate(snapshot);
        byte[] bytes = snapshot.toString(2).getBytes(StandardCharsets.UTF_8);
        if (bytes.length > MAX_IMPORT_BYTES)
            throw new IllegalArgumentException("Копия превышает 64 МиБ. Экспортируйте радиоизмерения по сессиям.");
        return new PreparedBackup(bytes, describe(snapshot));
    }

    public static JSONObject readBackup(Context context, Uri uri) throws Exception {
        InputStream input = context.getContentResolver().openInputStream(uri);
        if (input == null) throw new IOException("Не удалось открыть файл резервной копии");
        return readBackup(input, MAX_IMPORT_BYTES);
    }

    static JSONObject readBackup(InputStream input, long limit) throws Exception {
        // Count actual UTF-8 bytes (not Java chars), including decoder read-ahead.
        InputStream bounded = new FilterInputStream(input) {
            private long total;

            private void count(int amount) throws IOException {
                if (amount > 0 && (total += amount) > limit)
                    throw new IOException("Файл резервной копии превышает 64 МиБ");
            }

            @Override public int read() throws IOException {
                int value = in.read();
                if (value >= 0) count(1);
                return value;
            }

            @Override public int read(byte[] b, int off, int len) throws IOException {
                int amount = in.read(b, off, len);
                count(amount);
                return amount;
            }
        };
        StringBuilder out = new StringBuilder();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(bounded,
                StandardCharsets.UTF_8.newDecoder()
                    .onMalformedInput(CodingErrorAction.REPORT)
                    .onUnmappableCharacter(CodingErrorAction.REPORT)))) {
            char[] buffer = new char[8192];
            int read;
            while ((read = reader.read(buffer)) != -1) {
                for (int i = 0; i < read; i++) {
                    if (buffer[i] == 0) throw new IllegalArgumentException("Файл содержит недопустимый нулевой символ");
                }
                out.append(buffer, 0, read);
            }
        }
        JSONTokener parser = new JSONTokener(out.toString());
        Object parsed = parser.nextValue();
        if (!(parsed instanceof JSONObject) || parser.nextClean() != '\0')
            throw new IllegalArgumentException("Файл не содержит одну резервную копию JSON");
        JSONObject root = upgradeLegacy((JSONObject) parsed);
        validate(root);
        return root;
    }

    /** Копии, сделанные до переименования, читаются: меняются только метка формата и имена разделов настроек. */
    static JSONObject upgradeLegacy(JSONObject root) throws Exception {
        String oldBrand = "Site" + "Scope";
        if (!(oldBrand + "ProBackup").equals(root.optString("format"))) return root;
        root.put("format", "ContourScopeProBackup");
        JSONObject prefs = root.optJSONObject("preferences");
        if (prefs == null) return root;
        String oldPrefix = oldBrand.toLowerCase(Locale.ROOT) + "_";
        List<String> names = new ArrayList<String>();
        for (java.util.Iterator<String> it = prefs.keys(); it.hasNext(); ) names.add(it.next());
        for (String name : names)
            if (name.startsWith(oldPrefix)) prefs.put("contour_" + name.substring(oldPrefix.length()), prefs.remove(name));
        return root;
    }

    public static synchronized void restore(Context context, JSONObject root) throws Exception {
        validate(root);
        JSONObject prefsRoot = root.getJSONObject("preferences");

        JSONObject field = root.optJSONObject("field");
        if (field != null) ms.contour.scope.radio.FieldBackup.validate(field);
        // Decode everything before touching current data.
        List<DecodedPrefs> decoded = new ArrayList<DecodedPrefs>();
        for (String file : PREF_FILES) {
            JSONObject values = prefsRoot.optJSONObject(file);
            if (values == null) continue;
            DecodedPrefs item = new DecodedPrefs(file);
            JSONArray names = values.names();
            if (names != null) {
                for (int i = 0; i < names.length(); i++) {
                    String key = names.getString(i);
                    if ("dpi_bypass".equals(file) && "autostart".equals(key)) continue;
                    item.values.put(key, decodeValue(values.getJSONObject(key)));
                }
            }
            if ("dpi_bypass".equals(file)) item.values.put("autostart", false);
            decoded.add(item);
        }
        JSONObject routing = root.optJSONObject("routing");
        var routingRestore = routing == null ? null : ms.contour.scope.data.RestoredState.prepareRouteRestore(context, routing.getJSONArray("cards"));
        if (routing != null) {
            DecodedPrefs recovery = new DecodedPrefs(GeneralVpnBackup.PREFS);
            recovery.values.put(GeneralVpnBackup.KEY, GeneralVpnBackup.validate(routing.getJSONObject("catalogue")).toString());
            decoded.add(recovery);
            DecodedPrefs intent = new DecodedPrefs("app_route_autostart");
            intent.values.put("wanted", false);
            decoded.add(intent);
        }

        // TvStore writes can also update SQLite. Keep the same lock order: TV, then database.
        synchronized (TvStore.INSTANCE) {
            List<DecodedPrefs> before = new ArrayList<DecodedPrefs>();
            for (DecodedPrefs item : decoded) {
                DecodedPrefs old = new DecodedPrefs(item.file);
                for (Map.Entry<String, ?> entry : context.getSharedPreferences(item.file, Context.MODE_PRIVATE).getAll().entrySet()) {
                    Object value = entry.getValue();
                    old.values.put(entry.getKey(), value instanceof Set ? new HashSet<Object>((Set<?>) value) : value);
                }
                before.add(old);
            }
            JSONObject oldTv = TvStore.INSTANCE.exportState(context);
            SQLiteDatabase db = AppDatabase.get(context).write();
            ms.contour.scope.radio.FieldBackup.Restore fieldRestore = field == null ? null : ms.contour.scope.radio.FieldBackup.prepareRestore(context, field);
            boolean open = true;
            boolean tvChanged = false;
            try {
                db.beginTransaction();
                JSONObject database = root.optJSONObject("database");
                if (database != null) AppDatabase.get(context).restorePortable(database);
                writePreferences(context, decoded);
                if (database == null) AppDatabase.get(context).remigrateLegacy();
                tvChanged = true;
                if (root.has("tv")) TvStore.INSTANCE.restoreState(context, root.getJSONObject("tv"));
                else if (prefsRoot.has("contour_iptv")) TvStore.INSTANCE.restoreLegacy(context);
                if (routingRestore != null) routingRestore.apply();
                db.setTransactionSuccessful();
                try { db.endTransaction(); } finally { open = false; }
                if (fieldRestore != null) fieldRestore.commit();
                if (routingRestore != null) routingRestore.commit();
            } catch (Exception failure) {
                if (open) {
                    try { db.endTransaction(); } catch (Exception rollback) { failure.addSuppressed(rollback); }
                }
                if (routingRestore != null) try { routingRestore.rollback(); } catch (Exception rollback) { failure.addSuppressed(rollback); }
                try { writePreferences(context, before); } catch (Exception rollback) { failure.addSuppressed(rollback); }
                if (tvChanged) try { TvStore.INSTANCE.restoreState(context, oldTv); } catch (Exception rollback) { failure.addSuppressed(rollback); }
                throw failure;
            } finally {
                if (fieldRestore != null) fieldRestore.close();
            }
        }
        if (prefsRoot.has(TOOL_ROUTES)) ms.contour.scope.data.RestoredState.reloadToolRoutes(context);
        ms.contour.scope.radio.RadioWidget.refresh(context);
        ms.contour.scope.data.RestoredState.reload(context);
    }

    private static void writePreferences(Context context, List<DecodedPrefs> items) {
        for (DecodedPrefs item : items) {
            SharedPreferences.Editor editor = context.getSharedPreferences(item.file, Context.MODE_PRIVATE).edit().clear();
            for (Map.Entry<String, Object> entry : item.values.entrySet()) put(editor, entry.getKey(), entry.getValue());
            if (!editor.commit()) throw new IllegalStateException("Не удалось восстановить раздел " + item.file);
        }
    }

    public static String describe(JSONObject root) {
        JSONObject summary = root.optJSONObject("summary");
        long createdAt = root.optLong("createdAt");
        String date = createdAt > 0 ? new SimpleDateFormat("dd.MM.yyyy HH:mm", new Locale("ru", "RU")).format(new Date(createdAt)) : "неизвестно";
        JSONObject prefs = root.optJSONObject("preferences");
        JSONObject routes = prefs == null ? null : prefs.optJSONObject(TOOL_ROUTES);
        JSONObject field = root.optJSONObject("field");
        JSONObject routing = root.optJSONObject("routing");
        JSONObject catalogue = routing == null ? null : routing.optJSONObject("catalogue");
        String scope = (field == null ? "" : "\nРадиоизмерения: " + itemCount(field, "samples"))
            + "\nМаршруты инструментов: " + (routes == null ? "в этой копии нет" : routes.length() + " настроек")
            + (root.optJSONObject("routing")==null ? "\nКарточки маршрутизации в этой старой копии отсутствуют."
                : "\nКарточки маршрутизации: " + itemCount(root.optJSONObject("routing"),"cards") + " (без пересечения с текущими; отключены). Метаданные VPN без ключей.")
            + (catalogue == null ? "" : "\nМетаданные общего VPN: профили " + itemCount(catalogue,"profiles") + ", подписки " + itemCount(catalogue,"sources") + (catalogue.optBoolean("complete") ? "" : " (часть данных недоступна)"))
            + "\nНе входят: пароли, ключи доступа, ссылки подписок и серверы UCE, дампы, ТВ-записи и скачанные GeoIP-базы.";
        if (summary == null) return "Создана: " + date + scope;
        return "Создана: " + date + "\nПроекты: " + summary.optInt("projects") +
            " · SEO-аудиты: " + summary.optInt("audits") +
            " · IP-сканирования: " + summary.optInt("scans") +
            " · IPTV-снимки: " + summary.optInt("iptvSnapshots") +
            " · Каналы: " + summary.optInt("iptvChannels") +
            " · Подключения: " + summary.optInt("connections") +
            " · LAN-снимки: " + summary.optInt("inventorySnapshots") +
            " · Hosts-профили: " + summary.optInt("hostsProfiles") + scope;
    }

    public static String currentSummary(Context context) {
        JSONObject summary = summaryJson(context);
        return "Проекты: " + summary.optInt("projects") +
            " · SEO: " + summary.optInt("audits") +
            " · IP: " + summary.optInt("scans") +
            " · IPTV: " + summary.optInt("iptvChannels") + " каналов" +
            " · Подключения: " + summary.optInt("connections") +
            " · LAN-снимки: " + summary.optInt("inventorySnapshots") +
            " · Hosts-профили: " + summary.optInt("hostsProfiles")
            + "\nВключены настройки маршрутов инструментов, карточки без активных серверов и метаданные VPN. Не включены ключи, ссылки подписок, серверы UCE, дампы, ТВ-записи и скачанные GeoIP-базы.";
    }

    private static int itemCount(JSONObject obj, String key) {
        JSONArray array = obj.optJSONArray(key);
        return array == null ? 0 : array.length();
    }

    private static JSONObject summaryJson(Context context) {
        JSONObject result = new JSONObject();
        try {
            DataStore store = new DataStore(context);
            result.put("projects", store.projects().size());
            result.put("audits", store.audits().size());
            result.put("scans", store.scans().size());
            result.put("iptvSnapshots", store.iptvHistory().size());
            TvStore.INSTANCE.load(context);
            result.put("iptvChannels", TvStore.INSTANCE.snapshot().size());
            result.put("connections", ConnectionProfileStore.list(context).size());
            result.put("inventorySnapshots", DeviceInventoryStore.list(context).size());
            result.put("connectionEvents", ConnectionSessionStore.list(context).size());
            result.put("hostsProfiles", new HostsStore(context).profiles().size());
        } catch (Exception ignored) { }
        return result;
    }

    private static void validate(JSONObject root) throws Exception {
        if (!"ContourScopeProBackup".equals(root.optString("format"))) throw new IllegalArgumentException("Это не резервная копия Contour Scope Pro");
        int schema = root.optInt("schemaVersion", 0);
        if (schema < 1 || schema > SCHEMA_VERSION) throw new IllegalArgumentException("Неподдерживаемая версия резервной копии: " + schema);
        JSONObject prefs = root.optJSONObject("preferences");
        if (prefs == null) throw new IllegalArgumentException("В резервной копии отсутствуют данные");
        if (root.optJSONObject("field") != null) ms.contour.scope.radio.FieldBackup.validate(root.getJSONObject("field"));
        if (schema >= 14 && root.optJSONObject("field") == null) throw new IllegalArgumentException("В копии отсутствуют радиоизмерения");
        if (schema >= 15 && root.optJSONObject("routing") == null) throw new IllegalArgumentException("В копии отсутствуют метаданные маршрутизации");
        if (root.optJSONObject("routing") != null) {
            JSONObject routing = root.getJSONObject("routing");
            ms.contour.scope.data.RestoredState.validateRouteCards(routing.getJSONArray("cards"));
            GeneralVpnBackup.validate(routing.getJSONObject("catalogue"));
        }
        if (schema >= 5 && root.optJSONObject("database") == null) throw new IllegalArgumentException("В резервной копии отсутствует SQLite-раздел");
        if (root.has("database")) AppDatabase.validatePortable(root.getJSONObject("database"));
        if (schema >= 7 || root.has("tv")) TvStore.INSTANCE.validateState(root.getJSONObject("tv"));
        for (String file : PREF_FILES) {
            if (!prefs.has(file)) continue;
            JSONObject values = prefs.optJSONObject(file);
            if (values == null) throw new IllegalArgumentException("Повреждён раздел настроек: " + file);
            JSONArray names = values.names();
            if (names == null) continue;
            for (int i = 0; i < names.length(); i++) {
                String key = names.getString(i);
                Object value = decodeValue(values.getJSONObject(key));
                if (TOOL_ROUTES.equals(file) && !ms.contour.scope.data.RestoredState.validToolRoute(key, value))
                    throw new IllegalArgumentException("Недопустимая настройка маршрута инструмента");
            }
        }
    }

    private static JSONObject encodeValue(Object value) throws Exception {
        JSONObject out = new JSONObject();
        if (value instanceof String) { out.put("type", "string"); out.put("value", value); }
        else if (value instanceof Integer) { out.put("type", "int"); out.put("value", value); }
        else if (value instanceof Long) { out.put("type", "long"); out.put("value", value); }
        else if (value instanceof Float) { out.put("type", "float"); out.put("value", String.valueOf(value)); }
        else if (value instanceof Boolean) { out.put("type", "boolean"); out.put("value", value); }
        else if (value instanceof Set) {
            out.put("type", "stringSet");
            JSONArray array = new JSONArray();
            for (Object item : (Set<?>) value) array.put(String.valueOf(item));
            out.put("value", array);
        } else throw new IllegalArgumentException("Неподдерживаемый тип данных: " + value.getClass().getName());
        return out;
    }

    private static Object decodeValue(JSONObject encoded) throws Exception {
        String type = encoded.getString("type");
        Object value = encoded.opt("value");
        if ("string".equals(type) && value instanceof String) return value;
        if ("int".equals(type) && value instanceof Integer) return value;
        if ("long".equals(type) && (value instanceof Integer || value instanceof Long))
            return ((Number) value).longValue();
        if ("float".equals(type) && (value instanceof String || value instanceof Number)) {
            float result = Float.parseFloat(value.toString());
            if (!Float.isNaN(result) && !Float.isInfinite(result)) return result;
        }
        if ("boolean".equals(type) && value instanceof Boolean) return value;
        if ("stringSet".equals(type) && value instanceof JSONArray) {
            Set<String> values = new HashSet<String>();
            JSONArray array = (JSONArray) value;
            for (int i = 0; i < array.length(); i++) {
                Object item = array.get(i);
                if (!(item instanceof String)) throw new IllegalArgumentException("В наборе присутствует не строка");
                values.add((String) item);
            }
            return values;
        }
        throw new IllegalArgumentException("Недопустимый тип или значение настройки");
    }

    @SuppressWarnings("unchecked")
    private static void put(SharedPreferences.Editor editor, String key, Object value) {
        if (value instanceof String) editor.putString(key, (String) value);
        else if (value instanceof Integer) editor.putInt(key, (Integer) value);
        else if (value instanceof Long) editor.putLong(key, (Long) value);
        else if (value instanceof Float) editor.putFloat(key, (Float) value);
        else if (value instanceof Boolean) editor.putBoolean(key, (Boolean) value);
        else if (value instanceof Set) editor.putStringSet(key, (Set<String>) value);
    }

    private static final class DecodedPrefs {
        final String file;
        final java.util.LinkedHashMap<String, Object> values = new java.util.LinkedHashMap<String, Object>();
        DecodedPrefs(String file) { this.file = file; }
    }
}
