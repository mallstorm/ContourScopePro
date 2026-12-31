package ms.contour.scope;

import ms.contour.scope.storage.SecureStore;
import android.content.Context;
import android.content.SharedPreferences;

import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

/** Stores an ordered list of Xray profiles encrypted with Android Keystore. */
public final class XrayProfileStore {
    private static final String PREFS = "contour_xray_profiles_v2";
    private static final String LEGACY_PREFS = "contour_xray_profile_meta_v1";
    private static final String LEGACY_SECRET_KEY = "xray.profile.raw.v1";
    private static final String SECRET_PREFIX = "xray.profile.raw.v2.";
    private static final String KEY_IDS = "ids";
    private static final String KEY_ACTIVE = "activeId";

    private final SharedPreferences prefs;
    private final SharedPreferences legacyPrefs;
    private final SecretAccess secure;
    private static final Object STORE_LOCK = new Object();

    /** Package-private boundary for deterministic profile-store tests; production uses Android Keystore. */
    interface SecretAccess { String get(String key); void put(String key, String value) throws Exception; void clear(String key); }
    private static SecretAccess androidSecrets(Context context) {
        final SecureStore store = new SecureStore(context);
        return new SecretAccess() {
            @Override public String get(String key) { return store.get(key); }
            @Override public void put(String key, String value) throws Exception { store.put(key, value); }
            @Override public void clear(String key) { store.clear(key); }
        };
    }

    public static final class Info {
        public String id = "";
        public boolean configured;
        public boolean active;
        public String name = "";
        public String type = "";
        public String endpoint = "";
        public long updatedAt;

        public String label() {
            String title = name == null || name.trim().length() == 0 ? "Профиль Xray" : name.trim();
            return (active ? "● " : "") + title;
        }
    }

    public XrayProfileStore(Context context) { this(context, androidSecrets(context)); }

    XrayProfileStore(Context context, SecretAccess secretAccess) {
        prefs = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        legacyPrefs = context.getSharedPreferences(LEGACY_PREFS, Context.MODE_PRIVATE);
        secure = secretAccess;
        migrateLegacy();
    }

    /** Backward-compatible save: replace selected profile, or create the first one. */
    public Info save(String raw) throws Exception {
        synchronized (STORE_LOCK) {
            Info selected = info();
            return selected.configured ? replace(selected.id, raw) : add(raw);
        }
    }

    public Info add(String raw) throws Exception { synchronized (STORE_LOCK) { return insert(raw, XrayProfileParser.requireUsable(XrayProfileParser.parse(raw)), true); } }

    /** Import from the key catalogue without changing which server is currently selected. */
    public Info importFromCatalogue(String raw, boolean[] created) throws Exception {
        synchronized (STORE_LOCK) {
            XrayProfileParser.ParsedProfile parsed = XrayProfileParser.requireUsable(XrayProfileParser.parse(raw));
            String key = importIdentity(raw);
            for (Info profile : profiles()) {
                if (!parsed.type.equals(profile.type) || !parsed.endpoint.equals(profile.endpoint)) continue;
                String saved = raw(profile.id);
                if (isErrorPlaceholder(profile.id)) continue;
                if (key.equals(importIdentity(saved)) || sameOutbound(parsed, saved)) {
                    created[0] = false;
                    return profile;
                }
            }
            Info profile = insert(raw, parsed, ids().isEmpty());
            created[0] = true;
            return profile;
        }
    }

    private static String importIdentity(String raw) {
        String clean = raw.trim();
        if (clean.startsWith("{")) return clean; // JSON '#' may be part of actual configuration, not a URI label.
        int label = clean.indexOf('#');
        return label < 0 ? clean : clean.substring(0, label);
    }

    private static boolean sameOutbound(XrayProfileParser.ParsedProfile profile, String saved) {
        if (profile.outbound == null) return false;
        try {
            return profile.outbound.toString().equals(String.valueOf(XrayProfileParser.parse(saved).outbound));
        } catch (Exception invalid) {
            return false;
        }
    }

    private Info insert(String raw, XrayProfileParser.ParsedProfile parsed, boolean select) throws Exception {
        String id = UUID.randomUUID().toString();
        secure.put(secretKey(id), raw.trim());
        writeMetadata(id, parsed.name, parsed.type, parsed.endpoint, System.currentTimeMillis());
        List<String> ids = ids();
        ids.add(id);
        SharedPreferences.Editor edit = prefs.edit().putString(KEY_IDS, encodeIds(ids));
        if (select) edit.putString(KEY_ACTIVE, id);
        edit.apply();
        return info(id);
    }

    public Info replace(String id, String raw) throws Exception {
        synchronized (STORE_LOCK) {
            if (!containsId(id)) throw new IllegalArgumentException("Профиль Xray не найден");
            XrayProfileParser.ParsedProfile parsed = XrayProfileParser.requireUsable(XrayProfileParser.parse(raw));
            secure.put(secretKey(id), raw.trim());
            writeMetadata(id, parsed.name, parsed.type, parsed.endpoint, System.currentTimeMillis());
            return info(id);
        }
    }

    public void select(String id) {
        synchronized (STORE_LOCK) {
            if (!containsId(id) || raw(id).length() == 0) throw new IllegalArgumentException("Профиль Xray недоступен");
            if (isErrorPlaceholder(id)) throw new IllegalArgumentException(XrayProfileParser.PLACEHOLDER_ERROR);
            prefs.edit().putString(KEY_ACTIVE, id).apply();
        }
    }

    public void rename(String id, String name) {
        synchronized (STORE_LOCK) {
            if (!containsId(id)) throw new IllegalArgumentException("Профиль Xray не найден");
            String clean = name == null ? "" : name.trim();
            if (clean.length() == 0) throw new IllegalArgumentException("Введите название профиля");
            prefs.edit().putString(metaKey(id, "name"), clean).putLong(metaKey(id, "updatedAt"), System.currentTimeMillis()).apply();
        }
    }

    public void delete(String id) {
        synchronized (STORE_LOCK) {
            if (!containsId(id)) return;
            secure.clear(secretKey(id));
            SharedPreferences.Editor editor = prefs.edit();
            editor.remove(metaKey(id, "name")).remove(metaKey(id, "type")).remove(metaKey(id, "endpoint")).remove(metaKey(id, "updatedAt")).remove(metaKey(id, "configured"));
            List<String> ids = ids();
            ids.remove(id);
            String active = prefs.getString(KEY_ACTIVE, "");
            if (id.equals(active)) active = ids.isEmpty() ? "" : ids.get(0);
            editor.putString(KEY_IDS, encodeIds(ids)).putString(KEY_ACTIVE, active).apply();
        }
    }

    /** Backward-compatible clear: removes only the currently selected profile. */
    public void clear() {
        synchronized (STORE_LOCK) {
            Info selected = info();
            if (selected.id.length() > 0) delete(selected.id);
        }
    }

    public void clearAll() {
        synchronized (STORE_LOCK) {
            List<String> ids = ids();
            for (String id : ids) secure.clear(secretKey(id));
            prefs.edit().clear().apply();
        }
    }

    public String raw() {
        synchronized (STORE_LOCK) {
            Info selected = info();
            return selected.id.length() == 0 ? "" : raw(selected.id);
        }
    }

    public String raw(String id) { synchronized (STORE_LOCK) { return id == null || id.length() == 0 ? "" : secure.get(secretKey(id)); } }

    /** Original encrypted caption survives a rename and is authoritative. */
    public boolean isErrorPlaceholder(String id) {
        synchronized (STORE_LOCK) {
            String value = raw(id);
            try { return XrayProfileParser.isErrorPlaceholder(XrayProfileParser.parse(value)); }
            catch (Exception unreadable) {
                Info metadata = info(id);
                return ms.contour.scope.core.SubscriptionProfileSentinel.isError(metadata.name, metadata.endpoint, metadata.type);
            }
        }
    }

    /** Runtime entry point including automatic restart. */
    public String rawForConnection(String id) throws Exception {
        synchronized (STORE_LOCK) {
            String value = raw(id);
            if (!value.isEmpty()) XrayProfileParser.requireUsable(XrayProfileParser.parse(value));
            return value;
        }
    }

    public boolean configured() { synchronized (STORE_LOCK) { return info().configured; } }

    /** Selected profile. */
    public Info info() {
        synchronized (STORE_LOCK) {
            List<Info> all = profiles();
            if (all.isEmpty()) return new Info();
            String active = prefs.getString(KEY_ACTIVE, "");
            for (Info value : all) if (value.id.equals(active) && value.configured) return value;
            for (Info value : all) if (value.configured) {
                prefs.edit().putString(KEY_ACTIVE, value.id).apply();
                value.active = true;
                return value;
            }
            return all.get(0);
        }
    }

    public Info info(String id) {
        synchronized (STORE_LOCK) {
            Info value = new Info();
            if (id == null || id.length() == 0 || !containsId(id)) return value;
            value.id = id;
            value.name = prefs.getString(metaKey(id, "name"), "");
            value.type = prefs.getString(metaKey(id, "type"), "");
            value.endpoint = prefs.getString(metaKey(id, "endpoint"), "");
            value.updatedAt = prefs.getLong(metaKey(id, "updatedAt"), 0L);
            value.configured = prefs.getBoolean(metaKey(id, "configured"), false);
            value.active = id.equals(prefs.getString(KEY_ACTIVE, ""));
            return value;
        }
    }

    public List<Info> profiles() {
        synchronized (STORE_LOCK) {
            List<Info> result = new ArrayList<Info>();
            String active = prefs.getString(KEY_ACTIVE, "");
            for (String id : ids()) {
                Info value = new Info();
                value.id = id;
                value.name = prefs.getString(metaKey(id, "name"), "");
                value.type = prefs.getString(metaKey(id, "type"), "");
                value.endpoint = prefs.getString(metaKey(id, "endpoint"), "");
                value.updatedAt = prefs.getLong(metaKey(id, "updatedAt"), 0L);
                value.configured = prefs.getBoolean(metaKey(id, "configured"), false);
                value.active = id.equals(active);
                result.add(value);
            }
            return result;
        }
    }

    private void migrateLegacy() {
        synchronized (STORE_LOCK) {
            if (!ids().isEmpty()) return;
            String raw = secure.get(LEGACY_SECRET_KEY);
            if (raw.length() == 0) return;
            try {
                XrayProfileParser.ParsedProfile parsed = XrayProfileParser.parse(raw);
                String id = "legacy-" + UUID.randomUUID().toString();
                secure.put(secretKey(id), raw.trim());
                String name = legacyPrefs.getString("name", parsed.name);
                String type = legacyPrefs.getString("type", parsed.type);
                String endpoint = legacyPrefs.getString("endpoint", parsed.endpoint);
                long updatedAt = legacyPrefs.getLong("updatedAt", System.currentTimeMillis());
                writeMetadata(id, name, type, endpoint, updatedAt);
                prefs.edit().putString(KEY_IDS, id).putString(KEY_ACTIVE, id).apply();
                secure.clear(LEGACY_SECRET_KEY);
                legacyPrefs.edit().clear().apply();
            } catch (Exception ignored) {
                // Keep the old encrypted profile untouched if migration cannot be completed.
            }
        }
    }

    private void writeMetadata(String id, String name, String type, String endpoint, long updatedAt) {
        prefs.edit().putString(metaKey(id, "name"), name == null ? "" : name)
            .putString(metaKey(id, "type"), type == null ? "" : type)
            .putString(metaKey(id, "endpoint"), endpoint == null ? "" : endpoint)
            .putLong(metaKey(id, "updatedAt"), updatedAt).putBoolean(metaKey(id, "configured"), true).apply();
    }

    private boolean containsId(String id) { return id != null && ids().contains(id); }
    private List<String> ids() {
        List<String> result = new ArrayList<String>();
        String encoded = prefs.getString(KEY_IDS, "");
        if (encoded == null || encoded.length() == 0) return result;
        String[] split = encoded.split("\\n");
        for (String id : split) if (id != null && id.trim().length() > 0 && !result.contains(id.trim())) result.add(id.trim());
        return result;
    }
    private static String encodeIds(List<String> ids) {
        StringBuilder out = new StringBuilder();
        for (String id : ids) { if (out.length() > 0) out.append('\n'); out.append(id); }
        return out.toString();
    }
    private static String secretKey(String id) { return SECRET_PREFIX + id; }
    private static String metaKey(String id, String field) { return "p." + id + "." + field; }
}
