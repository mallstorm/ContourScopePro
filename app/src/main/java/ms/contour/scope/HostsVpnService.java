package ms.contour.scope;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.VpnService;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
/** One Android VpnService providing either BASIC Hosts DNS or combined Hosts + Xray full tunnel. */
public final class HostsVpnService extends VpnService {
    public static final String ACTION_START = "ms.contour.scope.hosts.START";
    public static final String ACTION_STOP = "ms.contour.scope.hosts.STOP";
    public static final String ACTION_RELOAD = "ms.contour.scope.hosts.RELOAD";
    public static final String ACTION_CAPTURE_START = "ms.contour.scope.hosts.CAPTURE_START";
    public static final String ACTION_CAPTURE_STOP = "ms.contour.scope.hosts.CAPTURE_STOP";
    public static final String ACTION_INSPECTOR_START = "ms.contour.scope.hosts.INSPECTOR_START";
    public static final String ACTION_INSPECTOR_STOP = "ms.contour.scope.hosts.INSPECTOR_STOP";
    public static final String EXTRA_FILTER = "filter";
    public static final String EXTRA_MODE = "mode";
    public static final String MODE_BASIC = "BASIC";
    public static final String MODE_XRAY = "XRAY";
    public static final String MODE_SINGBOX = "SINGBOX";
    public static final String EXTRA_SINGBOX_ID = "singbox_profile_id";
    public static final String PREFS = "hosts_manager_state";
    public static final String KEY_STATE = "lifecycleState";
    public static final String STATE_OFF = "OFF";
    public static final String STATE_STARTING = "STARTING";
    public static final String STATE_ACTIVE = "ACTIVE";
    public static final String STATE_STOPPING = "STOPPING";
    public static final String STATE_ERROR = "ERROR";
    private static final int NOTIFICATION_ID = 32030;
    private static final String CHANNEL = "contour_hosts";
    volatile boolean running;
    volatile long sessionTicket;
    private volatile boolean internalRestart;
    volatile String activeMode = "";
    private volatile int generation;
    private ParcelFileDescriptor tunnel;
    private Thread worker;
    private Thread watchdog;
    private Thread heartbeat;
    Thread healthProbe;
    private Thread servicePulse;
    private volatile boolean servicePulseRunning;
    private final Object startupLock = new Object();
    private volatile Thread starter;
    volatile int startRequest;
    XrayRuntime xrayRuntime;
    private SingBoxRuntime singBoxRuntime;
    volatile Map<String,List<InetAddress>> overrides = new LinkedHashMap<String,List<InetAddress>>();
    private InetAddress upstream;
    private Network underlyingNetwork;
    private ms.contour.scope.vpn.TunTee captureTee;
    /** Пустой туннель защиты: маршруты ведут в него, пакеты никуда не передаются. */
    private volatile ParcelFileDescriptor blocker;
    final Object reloadLock = new Object();
    @Override public void onCreate() {
        super.onCreate();
        createChannel();
        servicePulseRunning = true;
        servicePulse = new Thread(new Runnable() { @Override public void run() {
            try {
                while (servicePulseRunning) {
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                        .putLong("serviceHeartbeatAt", System.currentTimeMillis())
                        .putInt("servicePid", android.os.Process.myPid()).apply();
                    Thread.sleep(1500L);
                }
            } catch (InterruptedException ignored) { }
        } }, "ContourScopeVpnServicePulse");
        servicePulse.start();
    }
    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null) { stopSelf(); return START_NOT_STICKY; }
        String action = intent.getAction();
        long commandTicket = ms.contour.scope.vpn.session.VpnSessionManager.ticket(intent);
        if (ACTION_START.equals(action)) {
            String commandMode = normalizeMode(intent.getStringExtra(EXTRA_MODE));
            if (!ms.contour.scope.vpn.session.VpnSessionManager.acceptsStart(ms.contour.scope.vpn.session.VpnSessionManager.INSTANCE.hostsOwner(commandMode), commandTicket)) { if (!running && starter == null) stopSelf(startId); return START_NOT_STICKY; }
            sessionTicket = commandTicket;
        } else if (commandTicket != sessionTicket || commandTicket == 0) return START_NOT_STICKY;
        if (ACTION_STOP.equals(action)) {
            internalRestart = false;
            updateState(STATE_STOPPING, false, activeMode, "Остановка VPN…", "", "", "", "");
            cancelPendingStart();
            dropBlocker();
            stopVpn("Остановлено", true);
            stopSelf();
            return START_NOT_STICKY;
        }
        if (ms.contour.scope.vpn.session.VpnContract.HOSTS_ROTATE.equals(action)) {
            final long request = intent.getLongExtra(ms.contour.scope.vpn.session.VpnContract.ROTATION_ID, 0);
            final String from = intent.getStringExtra(ms.contour.scope.vpn.session.VpnContract.ROTATION_FROM);
            final String to = intent.getStringExtra(ms.contour.scope.vpn.session.VpnContract.ROTATION_TO);
            if (from != null && to != null && rotationRequested(request, from, to)) {
                final int starting = startRequest;
                final int token = generation;
                new Thread(() -> XrayHotRotation.rotate(this, request, from, to, commandTicket, token, starting), "ContourScopeXrayRotation").start();
            }
            return START_NOT_STICKY;
        }
        String requested = normalizeMode(intent == null ? null : intent.getStringExtra(EXTRA_MODE));
        if (ACTION_START.equals(action) && intent.hasExtra("direct_mode")) ms.contour.scope.vpn.VpnSettings.setDirectMode(this, intent.getBooleanExtra("direct_mode", false));
        if (intent != null && intent.hasExtra(EXTRA_SINGBOX_ID)) {
            String keyId = intent.getStringExtra(EXTRA_SINGBOX_ID);
            if (keyId != null) getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                .putString(EXTRA_SINGBOX_ID, keyId).apply();
        }
        if (requested.length() == 0) requested = normalizeMode(getSharedPreferences(PREFS, MODE_PRIVATE).getString("desiredMode", MODE_BASIC));
        if (requested.length() == 0) requested = MODE_BASIC;
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString("desiredMode", requested).apply();
        if (ACTION_CAPTURE_START.equals(action) || ACTION_CAPTURE_STOP.equals(action)) {
            if (!running) { if (tunnel == null && starter == null && blocker == null) stopSelf(); return START_NOT_STICKY; }
            final boolean enable = ACTION_CAPTURE_START.equals(action);
            final String filter = intent == null ? "" : intent.getStringExtra(EXTRA_FILTER);
            new Thread(new Runnable() { @Override public void run() { switchCapture(enable, filter == null ? "" : filter); } }, "ContourScopeCaptureSwitch").start();
            return START_STICKY;
        }
        if (ACTION_INSPECTOR_START.equals(action) || ACTION_INSPECTOR_STOP.equals(action)) {
            if (!running) { if (tunnel == null && starter == null && blocker == null) stopSelf(); return START_NOT_STICKY; }
            final boolean enableInspector = ACTION_INSPECTOR_START.equals(action);
            new Thread(new Runnable() { @Override public void run() { switchInspector(enableInspector); } }, "ContourScopeTlsInspectorSwitch").start();
            return START_STICKY;
        }
        if (ACTION_RELOAD.equals(action)) {
            if (running && MODE_BASIC.equals(activeMode)) {
                loadOverrides();
                new Thread(new Runnable() { @Override public void run() {
                    try { upstream = findUpstreamDns(underlyingNetwork); } catch (Exception ignored) { }
                    setMessage("BASIC · адреса и DNS обновлены без разрыва · upstream " + (upstream == null ? "?" : upstream.getHostAddress()));
                    VpnDiagnostics.log(HostsVpnService.this, "BASIC_HOT_RELOAD", "hosts=" + overrides.size());
                } }, "ContourScopeBasicReload").start();
                return START_STICKY;
            }
            if (running && MODE_XRAY.equals(activeMode)) {
                new Thread(() -> XrayHotRotation.reload(this), "ContourScopeXrayReload").start();
                return START_STICKY;
            }
            if (!running) { if (tunnel == null && starter == null && blocker == null) stopSelf(); return START_NOT_STICKY; }
        }
        final String requestedMode = requested;
        XrayProfilePreflight.cancel();
        final int request = ++startRequest;
        Thread previous = starter;
        if (previous != null && previous != Thread.currentThread()) previous.interrupt();
        startForeground(NOTIFICATION_ID, notification("Запуск " + requestedMode + "…"));
        updateState(STATE_STARTING, false, requestedMode, "Запуск " + requestedMode + "…", "", "", "", "");
        starter = new Thread(new Runnable() {
            @Override public void run() { startRequestedMode(requestedMode, request); }
        }, "ContourScopeVpnStarter");
        starter.start();
        return START_STICKY;
    }
    /**
     * VpnService.onStartCommand runs on Android's main thread. Socket probes and the
     * embedded-core bootstrap must stay off that thread or Android throws
     * NetworkOnMainThreadException before the remote profile can be tested.
     */
    private void startRequestedMode(String requested, int request) {
        synchronized (startupLock) {
            try {
                ensureStartCurrent(request);
                // VPN в Android один: слот выдаёт менеджер сеансов, он же освобождает его от других режимов.
                if (!ms.contour.scope.vpn.session.VpnSessionManager.acceptsHostsStart(sessionTicket)) throw new InterruptedException("VPN-сеанс отменён");
                internalRestart = true;
                if (running || tunnel != null || xrayRuntime != null || singBoxRuntime != null) {
                    // Защита поднимается до закрытия прежнего туннеля, поэтому промежутка с прямым выходом нет.
                    if (!MODE_BASIC.equals(requested) && !MODE_BASIC.equals(activeMode)) raiseBlocker();
                    stopVpn("Перезапуск VPN", false);
                }
                ensureStartCurrent(request);
                startMode(requested, request);
            } catch (Throwable e) {
                if (request != startRequest || Thread.currentThread().isInterrupted()) {
                    VpnDiagnostics.log(this, "VPN_START_CANCELLED", "request=" + request);
                    return;
                }
                String message = "Ошибка запуска " + requested + ": " + safeMessage(e);
                VpnDiagnostics.log(this, "VPN_START_FAILED", message);
                if (blocker != null && !MODE_BASIC.equals(requested)) { holdBlocked(message); return; }
                if ((MODE_XRAY.equals(requested) || MODE_SINGBOX.equals(requested)) && !(e instanceof VpnNetworkCoordinator.VpnSlotException)
                        && !(e instanceof AppScopeException)) {
                    stopVpn(message, false);
                    startForeground(NOTIFICATION_ID, notification("XRAY недоступен · возврат в BASIC…"));
                    try {
                        ensureStartCurrent(request);
                        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString("desiredMode", MODE_BASIC).apply();
                        startMode(MODE_BASIC, request);
                        updateState(STATE_ACTIVE, true, MODE_BASIC, "Fallback BASIC · " + message, "", "", "", "");
                        VpnDiagnostics.log(this, "XRAY_START_FALLBACK", "BASIC restored after startup failure");
                        return;
                    } catch (Throwable fallback) {
                        String fallbackMessage = message + "; BASIC также не запущен: " + safeMessage(fallback);
                        VpnDiagnostics.log(this, "VPN_FALLBACK_FAILED", fallbackMessage);
                        stopVpn(fallbackMessage, true, STATE_ERROR); stopSelf();
                        return;
                    }
                }
                stopVpn(message, true, STATE_ERROR); stopSelf();
            } finally {
                internalRestart = false;
                if (starter == Thread.currentThread()) starter = null;
            }
        }
    }
    private void startMode(final String mode, final int request) throws Exception {
        ensureStartCurrent(request);
        if (VpnService.prepare(this) != null) {
            VpnDiagnostics.log(this, "VPN_PERMISSION_REQUIRED", "another VPN app owns the prepared slot");
            throw new VpnNetworkCoordinator.VpnSlotException("Системное разрешение VPN передано другому приложению. Вернитесь в Hosts Manager, нажмите «Применить» и подтвердите системный запрос.");
        }
        updateState(STATE_STARTING, false, mode, "Проверка системного VPN-слота…", "", "", "", "");
        final Network underlay = VpnNetworkCoordinator.awaitReady(this, 15000L, new VpnNetworkCoordinator.Cancellation() {
            @Override public void check() throws InterruptedException { ensureStartCurrent(request); }
        }, new VpnNetworkCoordinator.StatusListener() {
            @Override public void onStatus(String message) {
                updateState(STATE_STARTING, false, mode, message, "", "", "", "");
            }
        }, blocker != null);
        ensureStartCurrent(request);
        underlyingNetwork = underlay;
        loadOverrides(); generation++;
        updateState(STATE_STARTING, false, mode, "VPN-слот свободен · запуск " + mode + "…", "", "", "", "");
        if (MODE_XRAY.equals(mode)) {
            VpnDiagnostics.log(this, "VPN_UNDERLAY_READY", VpnNetworkCoordinator.describe(this, underlay));
            startXrayVpn(generation, request, underlay);
        } else if (MODE_SINGBOX.equals(mode)) {
            VpnDiagnostics.log(this, "VPN_UNDERLAY_READY", VpnNetworkCoordinator.describe(this, underlay));
            startSingBoxVpn(generation, request, underlay);
        } else startBasicVpn(generation, "BASIC · локальная hosts/DNS-подмена", underlay);
        ensureStartCurrent(request);
    }
    private void ensureStartCurrent(int request) throws InterruptedException {
        if (request != startRequest || Thread.currentThread().isInterrupted()) throw new InterruptedException("VPN start request superseded");
    }
    private void startBasicVpn(final int token, String status, Network underlay) throws Exception {
        upstream = findUpstreamDns(underlay);
        Builder builder = new Builder().setSession("ContourScope Hosts BASIC").setMtu(1500)
            .addAddress("10.203.0.2", 32).addRoute("10.203.0.1", 32).addDnsServer("10.203.0.1");
        if (Build.VERSION.SDK_INT >= 29) builder.setMetered(false);
        if (underlay != null) builder.setUnderlyingNetworks(new Network[]{underlay});
        applyAppScope(builder);
        ParcelFileDescriptor local = builder.establish();
        if (local == null) throw new IllegalStateException("Android не создал VPN-интерфейс");
        tunnel = local;
        dropBlocker(); activeMode = MODE_BASIC; running = true;
        if (underlay != null) {
            boolean set = setUnderlyingNetworks(new Network[]{underlay});
            VpnDiagnostics.log(this, "VPN_UNDERLYING_SET", "mode=BASIC, success=" + set);
        }
        updateNotification("BASIC · Hosts активен");
        updateState(STATE_ACTIVE, true, MODE_BASIC, status + " · upstream " + upstream.getHostAddress(), "", "", "", "");
        startBasicHeartbeat(token);
        VpnDiagnostics.log(this, "BASIC_READY", "upstream=" + upstream.getHostAddress() + ", hosts=" + overrides.size());
        worker = new Thread(new Runnable() { @Override public void run() { packetLoop(local, token); } }, "ContourScopeHostsBasic");
        worker.start();
    }
    /**
     * Dedicated full-tunnel mode. Reuses ContourScope's single Android TUN and
     * HEV bridge, but routes all TCP/UDP through a separate sing-box process.
     * The site-wide Xray runtime is never initialized in this mode.
     */
    private void startSingBoxVpn(final int token, final int request, Network underlay) throws Exception {
        if (!supportsArm64()) throw new IllegalStateException("sing-box требуется arm64-v8a");
        String selectedId = getSharedPreferences(PREFS, MODE_PRIVATE).getString(EXTRA_SINGBOX_ID, "");
        final String profileName, profileId, profileEndpoint, profileLink;
        if (selectedId.startsWith("uce:")) {
            // Профиль из единой базы UCE; подключённым он станет только после проверки трафика.
            ms.contour.scope.uce.ServerRecord record = ms.contour.scope.uce.UceEngine.get(this).server(Long.parseLong(selectedId.substring(4)));
            if (record == null || record.getEngine() != ms.contour.scope.uce.Engine.SINGBOX || record.getLink().length() == 0)
                throw new IllegalStateException("Профиль sing-box в базе подключений недоступен");
            profileName = record.getName(); profileId = selectedId; profileEndpoint = record.getEndpoint(); profileLink = record.getLink();
        } else {
            ms.contour.scope.keys.KeyItem key = null;
            for (ms.contour.scope.keys.KeyItem item : ms.contour.scope.keys.KeyStore.INSTANCE.load(this)) {
                if (item.getId().equals(selectedId)) { key = item; break; }
            }
            if (key == null || !ms.contour.scope.keys.SingBoxConfig.INSTANCE.getTypes().contains(key.getType()))
                throw new IllegalStateException("Сначала выберите профиль Hysteria2, TUIC, WireGuard, OpenVPN или AnyTLS");
            if (!key.getAlive()) throw new IllegalStateException("Профиль не подтверждён проверкой подключения");
            profileName = key.getName(); profileId = key.getId(); profileEndpoint = key.getHost() + ":" + key.getPort(); profileLink = key.getLink();
        }
        updateState(STATE_STARTING, false, MODE_SINGBOX, "Подготовка sing-box…", profileName, profileId, profileEndpoint, "sing-box 1.14.4");
        Builder builder = new Builder().setSession("ContourScope sing-box").setMtu(1500)
            .addAddress("10.10.14.1", 30).addRoute("0.0.0.0", 0).addDnsServer("1.1.1.1")
            .addAddress("fc00::10:10:14:1", 126).addRoute("::", 0).addDnsServer("2606:4700:4700::1111");
        if (Build.VERSION.SDK_INT >= 29) builder.setMetered(false);
        if (underlay != null) builder.setUnderlyingNetworks(new Network[]{underlay});
        applyAppScope(builder);
        ParcelFileDescriptor local = builder.establish();
        if (local == null) throw new IllegalStateException("Android не предоставил TUN sing-box");
        tunnel = local;
        dropBlocker();
        if (underlay != null) setUnderlyingNetworks(new Network[]{underlay});
        Thread.sleep(650L);
        ensureStartCurrent(request);
        singBoxRuntime = new SingBoxRuntime(this);
        singBoxRuntime.start(local, profileLink);
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putInt("uceSingboxPort", singBoxRuntime.socksPort()).apply();
        ensureStartCurrent(request);
        if (!waitForVpnNetwork(3000L)) throw new IllegalStateException("Android не подтвердил VPN сеть sing-box");
        activeMode = MODE_SINGBOX;
        running = true;
        updateNotification("sing-box · " + profileName);
        updateState(STATE_ACTIVE, true, MODE_SINGBOX,
            "sing-box · туннель поднят · Интернет проверяется…",
            profileName, profileId, profileEndpoint, "sing-box 1.14.4");
        watchdog = new Thread(new Runnable() { @Override public void run() {
            try {
                while (running && token == generation && MODE_SINGBOX.equals(activeMode)) {
                    Thread.sleep(4000L);
                    SingBoxRuntime current = singBoxRuntime;
                    if (current == null || !current.isRunning() || !isVpnNetworkVisible()) {
                        fallbackSingBoxToBasic(token, "sing-box или VPN-интерфейс остановился");
                        return;
                    }
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit().putLong("heartbeatAt", System.currentTimeMillis()).apply();
                }
            } catch (InterruptedException ignored) { }
        } }, "ContourScopeSingBoxWatchdog");
        watchdog.start();
        final SingBoxRuntime healthRuntime = singBoxRuntime;
        healthProbe = new Thread(new Runnable() { @Override public void run() {
            try {
                long delay = healthRuntime.probeOutbound();
                synchronized (HostsVpnService.this) { if (!running || token != generation || !MODE_SINGBOX.equals(activeMode) || singBoxRuntime != healthRuntime) return;
                updateNotification("sing-box · " + profileName + " · " + delay + " мс");
                markVerified(profileId, delay);
                updateState(STATE_ACTIVE, true, MODE_SINGBOX,
                    "sing-box · контрольный HTTPS подтверждён · " + delay + " мс",
                    profileName, profileId, profileEndpoint, "sing-box 1.14.4");
                VpnDiagnostics.log(HostsVpnService.this, "SINGBOX_OUTBOUND_CONFIRMED",
                    "protocol verified, delay=" + delay + "ms"); }
            } catch (Throwable error) {
                synchronized (HostsVpnService.this) { if (!running || token != generation || !MODE_SINGBOX.equals(activeMode) || singBoxRuntime != healthRuntime) return;
                VpnControlHealth.reset(HostsVpnService.this, VpnControlHealth.FAILED); updateNotification("sing-box · Интернет НЕ подтверждён");
                updateState(STATE_ACTIVE, true, MODE_SINGBOX,
                    "sing-box · туннель поднят, Интернет не подтверждён: " + safeMessage(error),
                    profileName, profileId, profileEndpoint, "sing-box 1.14.4");
                VpnDiagnostics.log(HostsVpnService.this, "SINGBOX_OUTBOUND_FAILED", safeMessage(error)); }
            } finally {
                synchronized (HostsVpnService.this) { if (healthProbe == Thread.currentThread()) healthProbe = null; }
            }
        } }, "ContourScopeSingBoxHealthProbe");
        healthProbe.start();
    }
    private synchronized void fallbackSingBoxToBasic(int token, String message) {
        if (!running || token != generation || !MODE_SINGBOX.equals(activeMode)) return;
        VpnDiagnostics.log(this, "SINGBOX_FALLBACK", message);
        if (raiseBlocker()) { holdBlocked(message); return; }
        stopVpn(message, false);
        startForeground(NOTIFICATION_ID, notification("Возврат в BASIC…"));
        try {
            Network network = VpnNetworkCoordinator.awaitReady(this, 10000L, null, null);
            generation++; loadOverrides();
            startBasicVpn(generation, "Fallback BASIC · " + message, network);
        } catch (Exception error) {
            stopVpn("Не удалось восстановить BASIC: " + safeMessage(error), true, STATE_ERROR);
            stopSelf();
        }
    }
    private void startXrayVpn(final int token, final int request, Network underlay) throws Exception {
        if (!supportsArm64()) throw new IllegalStateException("XRAY-режим этой сборки доступен только на arm64-v8a");
        XrayProfileStore profileStore = new XrayProfileStore(this);
        final boolean direct = ms.contour.scope.vpn.VpnSettings.directMode(this);
        XrayProfileStore.Info selectedProfile = direct ? new XrayProfileStore.Info() : profileStore.info();
        int socksPort = XrayConfigBuilder.chooseSocksPort();
        VpnDiagnostics.log(this, "XRAY_SOCKS_PORT", socksPort == 10808 ? "10808" : "10808 занят другим приложением, выбран " + socksPort);
        XrayConfigBuilder.ConfigResult config = buildXrayConfig(direct, profileStore, selectedProfile);
        VpnDiagnostics.log(this, "XRAY_PROFILE", "type=" + config.profileType + ", endpoint=" + config.endpoint + ", " + config.transportSummary);
        updateState(STATE_STARTING, false, MODE_XRAY, "Проверка сервера через базовую сеть…", config.profileName, selectedProfile.id, config.endpoint, "");
        if (!direct) try {
            XrayProfilePreflight.Result endpointCheck = XrayProfilePreflight.checkOnNetwork(config.endpoint, underlay);
            VpnDiagnostics.log(this, "XRAY_ENDPOINT_READY", "endpoint=" + endpointCheck.host + ":" + endpointCheck.port + ", delay=" + endpointCheck.delayMs + "ms");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw e;
        } catch (Exception e) {
            // Some advanced profiles rely on custom DNS. Keep this a warning; the
            // real SOCKS/Reality/gRPC probe below remains authoritative.
            VpnDiagnostics.log(this, "XRAY_ENDPOINT_WARNING", safeMessage(e));
        }
        ensureStartCurrent(request);

        Builder builder = new Builder().setSession("ContourScope Hosts + Xray").setMtu(1500)
            .addAddress("10.10.14.1", 30).addRoute("0.0.0.0", 0).addDnsServer("1.1.1.1")
            .addAddress("fc00::10:10:14:1", 126).addRoute("::", 0).addDnsServer("2606:4700:4700::1111");
        if (Build.VERSION.SDK_INT >= 29) builder.setMetered(false);
        if (underlay != null) builder.setUnderlyingNetworks(new Network[]{underlay});
        applyAppScope(builder);
        ParcelFileDescriptor local = builder.establish();
        if (local == null) throw new IllegalStateException("Android не создал полный TUN-интерфейс");
        tunnel = local;
        dropBlocker();
        if (underlay != null) {
            boolean set = setUnderlyingNetworks(new Network[]{underlay});
            VpnDiagnostics.log(this, "VPN_UNDERLYING_SET", "mode=XRAY, success=" + set);
        }
        VpnDiagnostics.log(this, "VPN_TUN_ESTABLISHED", "fd=" + local.getFd() + ", ipv4=10.10.14.1/30, ipv6=fc00::10:10:14:1/126");
        // Give Android a short moment to finish switching away from a previous VPN.
        Thread.sleep(750L);
        ensureStartCurrent(request);
        updateState(STATE_STARTING, false, MODE_XRAY, "TUN создан · запуск Xray core…", config.profileName, selectedProfile.id, config.endpoint, "");
        ensureStartCurrent(request);

        xrayRuntime = new XrayRuntime(this);
        xrayRuntime.start(local, config.json);
        VpnDiagnostics.log(this, "XRAY_RUNTIME_RETURN", "bootstrap returned to service");
        ensureStartCurrent(request);
        final String bundledVersion = XrayAssets.version(this);
        boolean vpnVisible = waitForVpnNetwork(3000L);
        VpnDiagnostics.log(this, "VPN_NETWORK_CHECK", "visible=" + vpnVisible + ", own=true");
        if (!vpnVisible) throw new IllegalStateException("Android не подтвердил VPN-сеть «Контур»");

        activeMode = MODE_XRAY;
        running = true;
        updateNotification("XRAY · " + config.profileName + " · проверка Интернета");
        updateState(STATE_ACTIVE, true, MODE_XRAY,
            "XRAY · туннель поднят · проверка Интернета выполняется в фоне",
            config.profileName, selectedProfile.id, config.endpoint, bundledVersion);
        VpnDiagnostics.log(this, "XRAY_READY", "bootstrap confirmed, health=pending, type=" + config.profileType + ", endpoint=" + config.endpoint + ", hosts=" + config.hostsCount + ", core=" + bundledVersion);
        watchdog = new Thread(new Runnable() { @Override public void run() { watchdogLoop(token); } }, "ContourScopeXrayWatchdog");
        watchdog.start();
        startXrayHealthProbe(token, xrayRuntime, config, selectedProfile, bundledVersion);
    }
    private void startXrayHealthProbe(final int token, final XrayRuntime runtime,
                                      final XrayConfigBuilder.ConfigResult config,
                                      final XrayProfileStore.Info selectedProfile,
                                      final String version) {
        Thread previous = healthProbe;
        if (previous != null && previous != Thread.currentThread()) previous.interrupt();
        healthProbe = new Thread(new Runnable() { @Override public void run() {
            VpnDiagnostics.log(HostsVpnService.this, "XRAY_HEALTH_PROBE_START", "non-fatal background verification");
            try {
                long delay = runtime.probeOutbound(rotationTargets());
                synchronized (HostsVpnService.this) { if (!isCurrentXraySession(token, runtime)) return;
                if (selectedProfile.id.length() > 0 && ms.contour.scope.vpn.VpnSettings.appThroughTunnel(HostsVpnService.this)) ms.contour.scope.vpn.TunnelProxy.install(HostsVpnService.this);
                updateNotification("XRAY · " + config.profileName + " · " + delay + " мс");
                markVerified(selectedProfile.id, delay);
                updateState(STATE_ACTIVE, true, MODE_XRAY,
                    "XRAY · контрольный HTTPS через выбранный выход подтверждён · " + delay + " мс",
                    config.profileName, selectedProfile.id, config.endpoint, version);
                VpnDiagnostics.log(HostsVpnService.this, "XRAY_OUTBOUND_CONFIRMED",
                    "endpoint=" + config.endpoint + ", delay=" + delay + "ms"); }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                VpnDiagnostics.log(HostsVpnService.this, "XRAY_HEALTH_PROBE_CANCELLED", "session changed or VPN stopped");
            } catch (Throwable e) {
                synchronized (HostsVpnService.this) { if (!isCurrentXraySession(token, runtime)) return;
                String warning = safeMessage(e); VpnControlHealth.reset(HostsVpnService.this, VpnControlHealth.FAILED);
                updateNotification("XRAY активен · Интернет не подтверждён");
                updateState(STATE_ACTIVE, true, MODE_XRAY,
                    "XRAY · туннель активен · проверка Интернета не прошла: " + warning,
                    config.profileName, selectedProfile.id, config.endpoint, version);
                VpnDiagnostics.log(HostsVpnService.this, "XRAY_HEALTH_WARNING", warning); }
            } finally {
                synchronized (HostsVpnService.this) { if (healthProbe == Thread.currentThread()) healthProbe = null; }
            }
        } }, "ContourScopeXrayHealthProbe");
        healthProbe.start();
    }
    void markVerified(String profileId, long delay) {
        VpnControlHealth.verified(this, profileId, delay);
    }

    boolean isCurrentXraySession(int token, XrayRuntime runtime) {
        return running && token == generation && MODE_XRAY.equals(activeMode) && xrayRuntime == runtime;
    }
    private void packetLoop(ParcelFileDescriptor localTunnel, int token) {
        byte[] buffer = new byte[32767];
        try {
            FileInputStream input = new FileInputStream(localTunnel.getFileDescriptor());
            FileOutputStream output = new FileOutputStream(localTunnel.getFileDescriptor());
            while (running && token == generation && localTunnel == tunnel) {
                int length = input.read(buffer); if (length <= 0) continue;
                ms.contour.scope.vpn.CaptureHub.tap(buffer, length);
                HostsVpnPacket.QueryPacket query = HostsVpnPacket.parse(buffer, length); if (query == null) continue;
                byte[] dns = HostsVpnPacket.localDnsResponse(query, overrides); if (dns == null) dns = forward(query.dns);
                if (dns != null) { byte[] response = HostsVpnPacket.responsePacket(query, dns); ms.contour.scope.vpn.CaptureHub.tap(response, response.length); output.write(response); output.flush(); }
            }
        } catch (Exception e) {
            if (running && token == generation) {
                String message = "Ошибка DNS-VPN: " + safeMessage(e);
                VpnDiagnostics.log(this, "BASIC_PACKET_ERROR", safeMessage(e));
                stopVpn(message, false, STATE_ERROR);
            }
        } finally {
            if (token == generation && localTunnel == tunnel && running && MODE_BASIC.equals(activeMode)) { stopVpn("BASIC остановлен", false); stopSelf(); }
        }
    }
    private void watchdogLoop(int token) {
        int cycle = 0; final long trafficTicket = sessionTicket; final XrayRuntime initial = xrayRuntime;
        if (initial != null && isCurrentXraySession(token, initial) && ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(trafficTicket)) VpnBridgeTraffic.sample(trafficTicket, token, initial.trafficSnapshot(), android.os.SystemClock.elapsedRealtime());
        try {
            while (running && token == generation && MODE_XRAY.equals(activeMode)) {
                Thread.sleep(4000L);
                XrayRuntime runtime = xrayRuntime;
                if (runtime == null || !runtime.isRunning()) { fallbackToBasic(token, "Xray core или HEV неожиданно остановился"); return; }
                boolean vpnVisible = isVpnNetworkVisible();
                if (!vpnVisible) { fallbackToBasic(token, "Android VPN-сеть исчезла"); return; }
                getSharedPreferences(PREFS, MODE_PRIVATE).edit().putLong("heartbeatAt", System.currentTimeMillis()).apply();
                if (isCurrentXraySession(token, runtime) && ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(trafficTicket))
                    VpnBridgeTraffic.sample(trafficTicket, token, runtime.trafficSnapshot(), android.os.SystemClock.elapsedRealtime());
                cycle++;
                if (cycle % 3 == 0) VpnDiagnostics.log(this, "XRAY_HEARTBEAT", runtime.healthSummary() + ", vpnVisible=true");
            }
        } catch (InterruptedException ignored) { }
    }
    private synchronized void fallbackToBasic(int token, String reason) {
        if (!running || token != generation || !MODE_XRAY.equals(activeMode)) return;
        VpnDiagnostics.log(this, "XRAY_FALLBACK", reason);
        if (raiseBlocker()) { holdBlocked(reason); return; }
        stopVpn(reason, false);
        startForeground(NOTIFICATION_ID, notification("Аварийный возврат в BASIC…"));
        try {
            Network underlay = VpnNetworkCoordinator.awaitReady(this, 10000L, null, null);
            generation++; loadOverrides(); startBasicVpn(generation, "Fallback BASIC · " + reason, underlay);
        }
        catch (Exception e) { stopVpn("Не удалось восстановить BASIC: " + safeMessage(e), true, STATE_ERROR); stopSelf(); }
    }
    private byte[] forward(byte[] request) {
        DatagramSocket socket = null;
        try {
            socket = new DatagramSocket(); protect(socket); socket.setSoTimeout(3500);
            DatagramPacket out = new DatagramPacket(request, request.length, upstream, 53); socket.send(out);
            byte[] response = new byte[65535]; DatagramPacket in = new DatagramPacket(response, response.length); socket.receive(in);
            byte[] exact = new byte[in.getLength()]; System.arraycopy(in.getData(), in.getOffset(), exact, 0, in.getLength()); return exact;
        } catch (Exception ignored) { return null; }
        finally { if (socket != null) socket.close(); }
    }

    void loadOverrides() {
        Map<String,List<InetAddress>> map = new LinkedHashMap<String,List<InetAddress>>();
        try {
            HostsStore store = new HostsStore(this); HostsStore.Profile profile = store.activeProfile();
            if (profile != null) for (HostsEntry entry : store.entries(profile.id)) {
                if (!entry.enabled) continue; InetAddress address = InetAddress.getByName(entry.address);
                for (String rawHost : entry.hostnames) { String host = rawHost.toLowerCase(Locale.US); List<InetAddress> values = map.get(host); if (values == null) { values = new ArrayList<InetAddress>(); map.put(host, values); } values.add(address); }
            }
        } catch (Exception e) { VpnDiagnostics.log(this, "HOSTS_LOAD_ERROR", safeMessage(e)); }
        overrides = map;
    }
    private InetAddress findUpstreamDns(Network preferred) throws Exception {
        String custom = ms.contour.scope.vpn.VpnSettings.basicUpstream(this);
        if (custom.length() > 0) { try { String literal = HostsParser.normalizeAddress(custom); if (literal != null && literal.length() > 0) return InetAddress.getByName(literal); } catch (Exception ignored) { } }
        ConnectivityManager cm = (ConnectivityManager)getSystemService(Context.CONNECTIVITY_SERVICE);
        if (cm != null && preferred != null) {
            LinkProperties link = cm.getLinkProperties(preferred);
            if (link != null && !link.getDnsServers().isEmpty()) return link.getDnsServers().get(0);
        }
        if (cm != null) for (Network network : cm.getAllNetworks()) {
            NetworkCapabilities caps = cm.getNetworkCapabilities(network); if (caps == null || caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) continue;
            LinkProperties link = cm.getLinkProperties(network); if (link != null && !link.getDnsServers().isEmpty()) return link.getDnsServers().get(0);
        }
        return InetAddress.getByName("1.1.1.1");
    }

    private boolean waitForVpnNetwork(long timeoutMs) {
        long deadline = System.currentTimeMillis() + timeoutMs;
        do {
            if (isVpnNetworkVisible()) return true;
            try { Thread.sleep(100L); } catch (InterruptedException e) { Thread.currentThread().interrupt(); return false; }
        } while (System.currentTimeMillis() < deadline);
        return isVpnNetworkVisible();
    }

    private boolean isVpnNetworkVisible() {
        try {
            ConnectivityManager cm = (ConnectivityManager)getSystemService(Context.CONNECTIVITY_SERVICE);
            if (cm == null) return false;
            for (Network network : cm.getAllNetworks()) {
                NetworkCapabilities caps = cm.getNetworkCapabilities(network);
                if (caps == null || !caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) continue;
                if (Build.VERSION.SDK_INT >= 30 && caps.getOwnerUid() == android.os.Process.myUid()) return true;
                LinkProperties link = cm.getLinkProperties(network);
                if (link != null) {
                    String text = link.toString();
                    if (text.contains("10.10.14.1") || text.contains("fc00::10:10:14:1") || text.contains("10.203.0.2")) return true;
                }
            }
        } catch (Throwable ignored) { }
        return false;
    }

    private Notification notification(String text) {
        Intent open = ms.contour.scope.core.Screens.tool(this).putExtra("screen", "vpn");
        PendingIntent pending = PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder b = Build.VERSION.SDK_INT >= 26 ? new Notification.Builder(this, CHANNEL) : new Notification.Builder(this);
        b.setContentTitle("ContourScope Hosts / Xray").setContentText(text).setSmallIcon(android.R.drawable.stat_sys_download_done)
            .setContentIntent(pending).setOngoing(true).setCategory(Notification.CATEGORY_SERVICE);
        if (blocker != null) b.addAction(new Notification.Action.Builder(null, "Выключить защиту",
            PendingIntent.getService(this, 2, new Intent(this, HostsVpnService.class).setAction(ACTION_STOP).putExtra(ms.contour.scope.vpn.session.VpnContract.SESSION, sessionTicket), PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT)).build());
        return b.build();
    }

    void updateNotification(String text) { ((NotificationManager)getSystemService(Context.NOTIFICATION_SERVICE)).notify(NOTIFICATION_ID, notification(text)); }

    private void createChannel() {
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel c = new NotificationChannel(CHANNEL, "Hosts + Xray", NotificationManager.IMPORTANCE_LOW);
            c.setDescription("Локальные hosts-правила и комбинированный Xray VPN");
            ((NotificationManager)getSystemService(Context.NOTIFICATION_SERVICE)).createNotificationChannel(c);
        }
    }

    void updateState(String lifecycle, boolean active, String mode, String message, String profile, String profileId, String endpoint, String coreVersion) {
        if (sessionTicket <= 0 || !ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(sessionTicket)) return;
        if (internalRestart && STATE_OFF.equals(lifecycle) || STATE_ACTIVE.equals(lifecycle) && !ms.contour.scope.vpn.session.VpnSessionManager.acceptsHostsStart(sessionTicket)) return;
        long now = System.currentTimeMillis(); if (!active) VpnControlHealth.reset(this, STATE_STARTING.equals(lifecycle) ? VpnControlHealth.PENDING : VpnControlHealth.NONE);
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(KEY_STATE, lifecycle == null ? STATE_OFF : lifecycle)
            .putBoolean("active", active).putString("mode", mode == null ? "" : mode)
            .putString("message", message == null ? "" : message).putString("profile", profile == null ? "" : profile)
            .putString("profileId", profileId == null ? "" : profileId)
            .putString("endpoint", endpoint == null ? "" : endpoint).putString("coreVersion", coreVersion == null ? "" : coreVersion)
            .putLong("changedAt", now).putLong("heartbeatAt", active ? now : 0L)
            .putLong("serviceHeartbeatAt", now).putInt("servicePid", android.os.Process.myPid()).apply();
        VpnBridgeTraffic.transition(sessionTicket, generation, mode, profileId, active && STATE_ACTIVE.equals(lifecycle), android.os.SystemClock.elapsedRealtime());
        ms.contour.scope.vpn.session.VpnSessionManager.reportHosts(lifecycle == null ? STATE_OFF : lifecycle, mode == null ? "" : mode, message == null ? "" : message, blocker != null, sessionTicket);
    }
    private void startBasicHeartbeat(final int token) {
        if (heartbeat != null && heartbeat != Thread.currentThread()) heartbeat.interrupt();
        heartbeat = new Thread(new Runnable() { @Override public void run() {
            try {
                while (running && token == generation && MODE_BASIC.equals(activeMode)) {
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit().putLong("heartbeatAt", System.currentTimeMillis()).apply();
                    Thread.sleep(4000L);
                }
            } catch (InterruptedException ignored) { }
        } }, "ContourScopeBasicHeartbeat");
        heartbeat.start();
    }
    private synchronized void stopVpn(String message, boolean removeNotification) {
        stopVpn(message, removeNotification, STATE_OFF);
    }

    private synchronized void stopVpn(String message, boolean removeNotification, String lifecycle) {
        VpnBridgeTraffic.clear(sessionTicket, generation); generation++; running = false; activeMode = ""; underlyingNetwork = null;
        if (worker != null) { worker.interrupt(); worker = null; }
        if (watchdog != null && watchdog != Thread.currentThread()) watchdog.interrupt(); watchdog = null;
        if (heartbeat != null && heartbeat != Thread.currentThread()) heartbeat.interrupt(); heartbeat = null;
        if (healthProbe != null && healthProbe != Thread.currentThread()) healthProbe.interrupt(); healthProbe = null;
        ms.contour.scope.vpn.TunnelProxy.remove(this);
        if (xrayRuntime != null) { xrayRuntime.stop(); xrayRuntime = null; }
        if (singBoxRuntime != null) { singBoxRuntime.stop(); singBoxRuntime = null; }
        ms.contour.scope.dpi.DpiChain.release();
        if (captureTee != null) { try { captureTee.stop(); } catch (Throwable ignored) { } captureTee = null; }
        ms.contour.scope.vpn.CaptureHub.stop();
        ms.contour.scope.vpn.TlsInspectorHub.setEnabled(false);
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean("capturing", false).apply();
        if (tunnel != null) { try { tunnel.close(); } catch (Exception ignored) { } tunnel = null; }
        updateState(lifecycle, false, "", message, "", "", "", "");
        stopForeground(removeNotification);
    }

    /** Поднимает пустой туннель, если защита включена. false — защита выключена или Android отказал. */
    private synchronized boolean raiseBlocker() {
        if (!ms.contour.scope.vpn.VpnSettings.leakGuard(this)) return false;
        if (blocker != null) return true;
        try {
            Builder builder = new Builder().setSession("«Контур» · защита от утечки").setMtu(1500)
                .addAddress("10.10.15.1", 32).addRoute("0.0.0.0", 0).addDnsServer("10.10.15.2")
                .addAddress("fc00::10:10:15:1", 128).addRoute("::", 0);
            applyAppScope(builder);
            blocker = builder.establish();
        } catch (Exception e) { VpnDiagnostics.log(this, "LEAK_GUARD_FAILED", safeMessage(e)); }
        if (blocker != null) {
            ms.contour.scope.vpn.VpnSettings.setLeakHolding(this, true);
            VpnDiagnostics.log(this, "LEAK_GUARD_ON", "traffic is held");
        }
        return blocker != null;
    }

    private synchronized void dropBlocker() {
        ParcelFileDescriptor held = blocker; blocker = null;
        ms.contour.scope.vpn.VpnSettings.setLeakHolding(this, false);
        if (held != null) { try { held.close(); } catch (Exception ignored) { } VpnDiagnostics.log(this, "LEAK_GUARD_OFF", ""); }
    }

    /** VPN не работает, но служба остаётся и держит защитный туннель до нового сервера или выключения. */
    private void holdBlocked(String reason) {
        stopVpn("Трафик заблокирован защитой: " + reason, false, STATE_ERROR);
        startForeground(NOTIFICATION_ID, notification("Трафик заблокирован до нового подключения"));
    }

    private static final class AppScopeException extends IllegalStateException {
        AppScopeException() { super("Выбранные приложения недоступны. Заново откройте список приложений VPN."); }
    }

    /** Full-tunnel scope: all apps except ContourScope itself, or a non-empty Android allowlist. */
    private void applyAppScope(Builder builder) {
        java.util.Set<String> targets = ms.contour.scope.vpn.VpnSettings.targetApps(this);
        if (!targets.isEmpty() && ms.contour.scope.vpn.VpnSettings.targetsExcluded(this)) {
            // «Контур» всегда исключён, чтобы туннель не замкнулся сам на себя.
            try { builder.addDisallowedApplication(getPackageName()); } catch (Exception ignored) { }
            int excluded = 0;
            for (String app : targets) {
                if (app == null || app.length() == 0 || app.equals(getPackageName())) continue;
                try { builder.addDisallowedApplication(app); excluded++; } catch (Exception ignored) { }
            }
            VpnDiagnostics.log(this, "VPN_APP_SCOPE", "all except: " + excluded);
            return;
        }
        int allowed = 0;
        for (String app : targets) {
            if (app == null || app.length() == 0 || app.equals(getPackageName())) continue;
            try { builder.addAllowedApplication(app); allowed++; } catch (Exception ignored) { }
        }
        if (!targets.isEmpty() && allowed == 0) throw new AppScopeException();
        if (targets.isEmpty()) { try { builder.addDisallowedApplication(getPackageName()); } catch (Exception ignored) { } }
        VpnDiagnostics.log(this, "VPN_APP_SCOPE", allowed == 0 ? "all apps" : "selected apps: " + allowed);
    }

    XrayConfigBuilder.ConfigResult buildXrayConfig(boolean direct, XrayProfileStore profileStore, XrayProfileStore.Info selectedProfile) throws Exception {
        XrayConfigBuilder.ConfigResult config;
        if (direct) config = XrayConfigBuilder.buildDirect(overrides);
        else {
            String raw = selectedProfile.id.length() == 0 ? "" : profileStore.rawForConnection(selectedProfile.id);
            if (raw.length() == 0) throw new IllegalStateException("Сначала выберите профиль Xray");
            config = XrayConfigBuilder.build(raw, overrides);
        }
        config.json = ms.contour.scope.vpn.VpnSettings.applyDns(this, config.json);
        config.json = ms.contour.scope.vpn.Mitm.apply(this, config.json);
        if (!direct) config.json = ms.contour.scope.vpn.SplitRules.apply(this, config.json);
        config.json = ms.contour.scope.vpn.BlockRules.apply(this, config.json);
        int dpiPort = ms.contour.scope.dpi.DpiChain.ensure(this);
        if (dpiPort > 0) {
            config.json = ms.contour.scope.dpi.DpiChainConfig.apply(config.json, dpiPort);
            VpnDiagnostics.log(this, "DPI_CHAIN", "Xray направлен через byedpi, порт " + dpiPort);
        }
        return config;
    }

    void refreshTunnelProxy(boolean direct) {
        if (direct || !ms.contour.scope.vpn.VpnSettings.appThroughTunnel(this)) ms.contour.scope.vpn.TunnelProxy.remove(this);
        else if (ms.contour.scope.vpn.TunnelProxy.INSTANCE.getActive()) { ms.contour.scope.vpn.TunnelProxy.remove(this); ms.contour.scope.vpn.TunnelProxy.install(this); }
    }
    int configuredDnsCount() { return ms.contour.scope.vpn.VpnSettings.dnsServers(this).size(); }
    boolean acceptsRotation(long ticket) { return ms.contour.scope.vpn.session.VpnSessionManager.acceptsHostsStart(ticket); }
    boolean rotationRequested(long id, String from, String to) { return ms.contour.scope.vpn.VpnRotation.isRequested(id, from, to); }
    String[] rotationTargets() { return ms.contour.scope.vpn.VpnRotation.controlTargets(this, overrides.keySet()); }
    void rejectRotation(long id, String reason) { ms.contour.scope.vpn.VpnRotation.acknowledge(id, false, reason); }
    boolean confirmRotation(long id, String message, Runnable commit) { return ms.contour.scope.vpn.VpnRotation.confirm(id, message, commit); }
    synchronized void stopFailedRotation(long ticket, int token, int starting, XrayRuntime runtime) {
        if (!XrayHotRotation.current(this, ticket, token, starting, runtime)) return;
        if (raiseBlocker()) holdBlocked("не удалось восстановить прежний профиль Xray");
        else {
            stopVpn("Не удалось восстановить прежний профиль Xray", true, STATE_ERROR);
            stopSelf();
        }
    }

    /** Starts or stops traffic capture. In XRAY mode only the HEV bridge is restarted; the VPN stays up. */
    private void switchCapture(boolean enable, String filter) {
        synchronized (reloadLock) {
            if (!running) return;
            try {
                if (enable) {
                    ms.contour.scope.vpn.CaptureHub.start(new java.io.File(getFilesDir(), "captures"), filter);
                    attachPacketTap();
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean("capturing", true).apply();
                    VpnDiagnostics.log(this, "CAPTURE_START", "mode=" + activeMode + ", filter=" + (filter.length() == 0 ? "none" : "set"));
                } else {
                    ms.contour.scope.vpn.CaptureHub.stop();
                    detachPacketTapIfIdle();
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean("capturing", false).apply();
                    VpnDiagnostics.log(this, "CAPTURE_STOP", "mode=" + activeMode);
                }
            } catch (Throwable e) {
                ms.contour.scope.vpn.CaptureHub.stop();
                getSharedPreferences(PREFS, MODE_PRIVATE).edit().putBoolean("capturing", false).apply();
                setMessage("Запись трафика не запустилась: " + safeMessage(e));
                VpnDiagnostics.log(this, "CAPTURE_FAILED", safeMessage(e));
            }
        }
    }

    /** Attach a packet mirror only while PCAP recording or TLS Inspector needs it. */
    private void attachPacketTap() throws Exception {
        if (!MODE_XRAY.equals(activeMode) || captureTee != null || xrayRuntime == null || tunnel == null) return;
        ms.contour.scope.vpn.TunTee tee = new ms.contour.scope.vpn.TunTee(tunnel, this);
        tee.start();
        try { xrayRuntime.restartBridge(tee.getTunnelSide(), "packet tap attached"); captureTee = tee; }
        catch (Throwable e) {
            tee.stop();
            xrayRuntime.restartBridge(tunnel, "packet tap attach failed, original TUN");
            throw new IllegalStateException("Packet tap error", e);
        }
    }

    private void detachPacketTapIfIdle() {
        if (captureTee == null || ms.contour.scope.vpn.CaptureHub.active() ||
                ms.contour.scope.vpn.TlsInspectorHub.isEnabled()) return;
        ms.contour.scope.vpn.TunTee tee = captureTee;
        if (xrayRuntime != null && tunnel != null) {
            try { xrayRuntime.restartBridge(tunnel, "packet tap detached"); }
            catch (Exception e) {
                VpnDiagnostics.log(this, "PACKET_TAP_DETACH_FAILED", safeMessage(e));
                return; // Preserve working tee until a later retry or VPN shutdown.
            }
        }
        captureTee = null;
        tee.stop();
    }

    private void switchInspector(boolean enable) {
        synchronized (reloadLock) {
            if (!running || !MODE_XRAY.equals(activeMode)) return;
            try {
                if (enable) {
                    attachPacketTap();
                    ms.contour.scope.vpn.TlsInspectorHub.setEnabled(true);
                } else {
                    ms.contour.scope.vpn.TlsInspectorHub.setEnabled(false);
                    detachPacketTapIfIdle();
                }
                VpnDiagnostics.log(this, enable ? "TLS_INSPECTOR_START" : "TLS_INSPECTOR_STOP", "passive ClientHello metadata");
            } catch (Throwable e) {
                ms.contour.scope.vpn.TlsInspectorHub.setEnabled(false);
                setMessage("TLS Inspector: " + safeMessage(e));
                VpnDiagnostics.log(this, "TLS_INSPECTOR_FAILED", safeMessage(e));
                try { detachPacketTapIfIdle(); } catch (Throwable ignored) { }
            }
        }
    }

    void setMessage(String message) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString("message", message).putLong("changedAt", System.currentTimeMillis()).apply();
    }

    private void cancelPendingStart() {
        startRequest++;
        XrayProfilePreflight.cancel();
        XrayRuntime runtime = xrayRuntime;
        if (runtime != null) runtime.cancelProbe();
        Thread pending = starter;
        starter = null;
        if (pending != null && pending != Thread.currentThread()) pending.interrupt();
    }

    private static boolean supportsArm64() { for (String abi : Build.SUPPORTED_ABIS) if ("arm64-v8a".equalsIgnoreCase(abi)) return true; return false; }
    private static String normalizeMode(String mode) { if (MODE_XRAY.equalsIgnoreCase(mode)) return MODE_XRAY; if (MODE_SINGBOX.equalsIgnoreCase(mode)) return MODE_SINGBOX; if (MODE_BASIC.equalsIgnoreCase(mode)) return MODE_BASIC; return ""; }
    static String safeMessage(Throwable e) { String value = e.getMessage(); return value == null || value.length() == 0 ? e.getClass().getSimpleName() : value; }

    @Override public void onRevoke() { cancelPendingStart(); dropBlocker(); stopVpn("VPN отозван системой", true); stopSelf(); super.onRevoke(); }
    @Override public void onDestroy() {
        servicePulseRunning = false;
        if (servicePulse != null && servicePulse != Thread.currentThread()) servicePulse.interrupt();
        servicePulse = null;
        cancelPendingStart();
        if (!ms.contour.scope.vpn.session.VpnSessionManager.ownsHosts(sessionTicket)) { super.onDestroy(); return; }
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        String lifecycle = prefs.getString(KEY_STATE, STATE_OFF);
        String message = prefs.getString("message", "Служба остановлена");
        dropBlocker();
        stopVpn(STATE_ERROR.equals(lifecycle) ? message : "Служба остановлена", true, STATE_ERROR.equals(lifecycle) ? STATE_ERROR : STATE_OFF);
        super.onDestroy();
    }
}
