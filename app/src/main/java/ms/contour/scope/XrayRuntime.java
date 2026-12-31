package ms.contour.scope;

import android.content.Context;
import android.os.ParcelFileDescriptor;

import com.v2ray.ang.service.TProxyService;

import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.util.Arrays;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

import libv2ray.CoreCallbackHandler;
import libv2ray.CoreController;
import libv2ray.Libv2ray;

/** Owns the embedded Xray core and the HEV TUN-to-SOCKS bridge. */
public final class XrayRuntime {
    private static final long PROBE_TOTAL_TIMEOUT_MS = 30000L;
    private CoreController controller;
    private TProxyService tunnel;
    private final Context context;
    private final Object probeLock = new Object();
    private ProbeAttempt activeProbe;
    private static final class ProbeAttempt {
        final XrayHealthEndpoint endpoint;
        FutureTask<Long> task;
        Socket socket;
        ProbeAttempt(XrayHealthEndpoint endpoint) { this.endpoint = endpoint; }
    }
    private volatile boolean stopping;
    private volatile boolean started;
    private String lastConfig = "";
    private volatile XrayHealthEndpoint healthEndpoint;
    private long bridgeVersion;

    public XrayRuntime(Context context) { this.context = context.getApplicationContext(); }

    public synchronized void start(ParcelFileDescriptor vpnInterface, String config) throws Exception {
        stop();
        stopping = false;
        started = false;
        XrayAssets.prepare(context);
        VpnDiagnostics.log(context, "XRAY_CORE_START", "initializing embedded core");
        controller = Libv2ray.newCoreController(callbacks());
        try {
            registerFinder(controller);
            healthEndpoint = XrayHealthEndpoint.allocate();
            controller.startLoop(healthEndpoint.attach(config), 0);
            lastConfig = config;
            if (!controller.getIsRunning()) throw new IllegalStateException("Xray core не перешёл в рабочее состояние");
            VpnDiagnostics.log(context, "XRAY_CORE_READY", "embedded core is running");

            tunnel = new TProxyService(context, vpnInterface, XrayConfigBuilder.SOCKS_PORT);
            tunnel.startTun2Socks();
            bridgeVersion++;
            try { Thread.sleep(250L); } catch (InterruptedException e) { Thread.currentThread().interrupt(); throw e; }
            long[] stats = tunnel.stats();
            VpnDiagnostics.log(context, "HEV_READY", "jni started, stats=" + statsText(stats));
            started = true;
            VpnDiagnostics.log(context, "XRAY_RUNTIME_READY", "core and HEV bootstrap returned");
        } catch (Throwable e) {
            VpnDiagnostics.log(context, "XRAY_START_FAILED", safeMessage(e));
            stop();
            if (e instanceof Exception) throw (Exception)e;
            throw new IllegalStateException(safeMessage(e), e);
        }
    }

    /**
     * Performs the blocking SOCKS verification on its own cancellable worker with
     * an absolute deadline. The previous implementation relied only on SO_TIMEOUT;
     * on some Android builds a native/Xray handshake could outlive it and leave the
     * VpnService in STARTING indefinitely.
     */
    public long probeOutbound() throws Exception {
        return probeOutbound(XrayHealthEndpoint.HOSTS.clone());
    }

    long probeOutbound(final String[] targets) throws Exception {
        if (targets.length == 0) throw new IllegalArgumentException("Нет контрольной цели через Xray");
        final String[] exact = targets.clone();
        for (String target : exact) if (!XrayHealthEndpoint.targetAllowed(target)) throw new IllegalArgumentException("Неизвестная контрольная цель");
        final ProbeAttempt attempt;
        synchronized (this) {
            if (!started || stopping || healthEndpoint == null) throw new IllegalStateException("Xray health inlet не запущен");
            attempt = new ProbeAttempt(healthEndpoint);
            attempt.task = new FutureTask<>(() -> probeOutboundInternal(attempt, exact));
            synchronized (probeLock) {
                if (activeProbe != null) throw new IllegalStateException("Контрольная проверка уже выполняется");
                activeProbe = attempt;
            }
        }
        VpnDiagnostics.log(context, "XRAY_PROBE_ENTER", "deadline=" + PROBE_TOTAL_TIMEOUT_MS + "ms");
        new Thread(attempt.task, "ContourScopeXrayOutboundProbe").start();
        try {
            long delay = attempt.task.get(PROBE_TOTAL_TIMEOUT_MS, TimeUnit.MILLISECONDS);
            checkProbe(attempt);
            return delay;
        } catch (TimeoutException e) {
            VpnDiagnostics.log(context, "XRAY_OUTBOUND_TIMEOUT", "deadline=" + PROBE_TOTAL_TIMEOUT_MS + "ms");
            cancelAttempt(attempt);
            throw new SocketTimeoutException("Проверка Xray превысила 30 секунд");
        } catch (InterruptedException e) {
            cancelAttempt(attempt);
            Thread.currentThread().interrupt();
            throw e;
        } catch (java.util.concurrent.CancellationException e) {
            throw new InterruptedException("Xray probe cancelled");
        } catch (ExecutionException e) {
            Throwable cause = e.getCause();
            if (cause instanceof Exception) throw (Exception)cause;
            throw new IllegalStateException(safeMessage(cause), cause);
        } finally {
            synchronized (probeLock) { if (activeProbe == attempt) activeProbe = null; }
        }
    }

    private void checkProbe(ProbeAttempt attempt) throws InterruptedException {
        synchronized (probeLock) {
            if (activeProbe != attempt || stopping || Thread.currentThread().isInterrupted())
                throw new InterruptedException("Xray probe cancelled");
        }
    }

    private long probeOutboundInternal(ProbeAttempt attempt, String[] targets) throws Exception {
        Exception first = null;
        for (String target : targets) {
            checkProbe(attempt);
            try {
                long delay = socksConnect(attempt, target, 443, 12000);
                checkProbe(attempt);
                VpnDiagnostics.log(context, "XRAY_OUTBOUND_OK", "target=" + target + ":443, delay=" + delay + "ms");
                return delay;
            } catch (Exception e) {
                checkProbe(attempt);
                if (first == null) first = e;
                VpnDiagnostics.log(context, "XRAY_OUTBOUND_RETRY", "target=" + target + ":443, error=" + safeMessage(e));
            }
        }
        throw new IllegalStateException("Профиль не установил исходящее соединение: " + safeMessage(first));
    }

    private void registerFinder(CoreController target) {
        try {
            target.registerProcessFinder(new libv2ray.ProcessFinder() {
                @Override public long findProcessByConnection(String network, String sourceIp, long sourcePort, String destinationIp, long destinationPort) {
                    try {
                        android.net.ConnectivityManager cm = (android.net.ConnectivityManager)context.getSystemService(Context.CONNECTIVITY_SERVICE);
                        boolean udp = network != null && network.toLowerCase(java.util.Locale.US).startsWith("udp");
                        return XrayProcessOwner.find(cm, udp, sourceIp, sourcePort, destinationIp, destinationPort);
                    } catch (Throwable ignored) { return -1L; }
                }
            });
        } catch (Throwable e) {
            VpnDiagnostics.log(context, "XRAY_FINDER_SKIPPED", safeMessage(e));
        }
    }

    private CoreCallbackHandler callbacks() {
        return new CoreCallbackHandler() {
            @Override public long onEmitStatus(long code, String status) {
                VpnDiagnostics.log(context, "XRAY_STATUS_" + code, status);
                return 0L;
            }
            @Override public long startup() {
                VpnDiagnostics.log(context, "XRAY_CALLBACK", "startup");
                return 0L;
            }
            @Override public long shutdown() {
                VpnDiagnostics.log(context, "XRAY_CALLBACK", "shutdown");
                return 0L;
            }
        };
    }

    synchronized String currentConfig() { return lastConfig; }

    /**
     * Replaces the running core configuration (hosts, DNS) without touching the Android TUN
     * or the HEV bridge: the VPN slot stays owned, only in-flight connections are re-established.
     * If the new configuration is rejected, the previous one is started again.
     */
    public synchronized void reloadCore(String config) throws Exception {
        if (!started || stopping || controller == null) throw new IllegalStateException("Xray core не запущен");
        cancelProbe();
        String previous = lastConfig;
        try { if (controller.getIsRunning()) controller.stopLoop(); } catch (Throwable ignored) { }
        try {
            controller = Libv2ray.newCoreController(callbacks());
            registerFinder(controller);
            controller.startLoop(healthEndpoint.attach(config), 0);
            if (!controller.getIsRunning()) throw new IllegalStateException("Xray core не принял новую конфигурацию");
            lastConfig = config;
            VpnDiagnostics.log(context, "XRAY_CORE_RELOADED", "configuration replaced, TUN and HEV untouched");
        } catch (Throwable e) {
            VpnDiagnostics.log(context, "XRAY_RELOAD_FAILED", safeMessage(e));
            try {
                controller = Libv2ray.newCoreController(callbacks());
                registerFinder(controller);
                controller.startLoop(healthEndpoint.attach(previous), 0);
                VpnDiagnostics.log(context, "XRAY_RELOAD_ROLLBACK", "previous configuration restored");
            } catch (Throwable rollback) {
                VpnDiagnostics.log(context, "XRAY_RELOAD_ROLLBACK_FAILED", safeMessage(rollback));
            }
            if (e instanceof Exception) throw (Exception)e;
            throw new IllegalStateException(safeMessage(e), e);
        }
    }

    /**
     * Restarts only the HEV bridge on another descriptor: the real TUN, or the capture tee's
     * socket end. Xray core and the Android VPN interface keep running.
     */
    public synchronized void restartBridge(ParcelFileDescriptor descriptor, String reason) throws Exception {
        if (!started || stopping) throw new IllegalStateException("Xray runtime не запущен");
        if (tunnel != null) tunnel.stopTun2Socks();
        try { Thread.sleep(200L); } catch (InterruptedException e) { Thread.currentThread().interrupt(); throw e; }
        tunnel = new TProxyService(context, descriptor, XrayConfigBuilder.SOCKS_PORT);
        tunnel.startTun2Socks();
        bridgeVersion++;
        VpnDiagnostics.log(context, "HEV_BRIDGE_RESTARTED", reason);
    }

    public synchronized boolean isRunning() {
        try {
            return !stopping && started && controller != null && controller.getIsRunning() && tunnel != null && tunnel.isStarted();
        } catch (Throwable ignored) {
            return false;
        }
    }

    public synchronized String healthSummary() {
        boolean core = false;
        try { core = controller != null && controller.getIsRunning(); } catch (Throwable ignored) { }
        boolean hev = tunnel != null && tunnel.isStarted();
        long[] stats = tunnel == null ? null : tunnel.stats();
        return "core=" + core + ", hev=" + hev + ", stats=" + statsText(stats);
    }

    public synchronized long[] stats() { return tunnel == null ? null : tunnel.stats(); }

    /** Per-bridge cumulative counters, not process-wide TrafficStats. The bundled native JNI array
     * is four longs: tx packets, tx bytes, rx packets, rx bytes (HEV tunnel directions).
     * A bridge restart is a new epoch even if counters have already exceeded the old values. */
    public synchronized long[] trafficSnapshot() {
        if (tunnel == null || !tunnel.isStarted() || stopping || !started) return null;
        long[] counters = tunnel.stats();
        return counters == null || counters.length != 4 || counters[1] < 0 || counters[3] < 0
            ? null : new long[]{bridgeVersion, counters[1], counters[3]};
    }

    public void cancelProbe() {
        ProbeAttempt attempt;
        synchronized (probeLock) { attempt = activeProbe; }
        if (attempt != null) cancelAttempt(attempt);
    }

    private void cancelAttempt(ProbeAttempt attempt) {
        Socket socket;
        synchronized (probeLock) {
            if (activeProbe == attempt) activeProbe = null;
            socket = attempt.socket;
            attempt.socket = null;
        }
        attempt.task.cancel(true);
        if (socket != null) try { socket.close(); } catch (Exception ignored) { }
    }

    public synchronized void stop() {
        stopping = true;
        started = false;
        cancelProbe();
        healthEndpoint = null;
        boolean hadRuntime = tunnel != null || controller != null;
        if (tunnel != null) {
            tunnel.stopTun2Socks();
            tunnel = null;
        }
        if (controller != null) {
            try { if (controller.getIsRunning()) controller.stopLoop(); } catch (Throwable ignored) { }
            controller = null;
        }
        if (hadRuntime) VpnDiagnostics.log(context, "XRAY_STOP", "runtime stopped");
    }

    private long socksConnect(ProbeAttempt attempt, String host, int port, int timeoutMs) throws Exception {
        XrayHealthEndpoint endpoint = attempt.endpoint;
        if (endpoint == null || !XrayHealthEndpoint.targetAllowed(host) || port != 443)
            throw new IllegalStateException("Контрольный выход недоступен");
        Socket socket = new Socket();
        long started = System.nanoTime();
        try {
            synchronized (probeLock) {
                checkProbe(attempt);
                attempt.socket = socket;
            }
            socket.setSoTimeout(timeoutMs);
            socket.connect(new InetSocketAddress("127.0.0.1", endpoint.port), 3000);
            endpoint.socksConnect(socket,host,port);
            XrayHealthEndpoint.verifyHttps(socket,host,port,
                (javax.net.ssl.SSLSocketFactory)javax.net.ssl.SSLSocketFactory.getDefault(),timeoutMs);
            return TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - started);
        } finally {
            synchronized (probeLock) { if (attempt.socket == socket) attempt.socket = null; }
            try { socket.close(); } catch (Exception ignored) { }
        }
    }

    private static String statsText(long[] stats) {
        return stats == null ? "unavailable" : Arrays.toString(stats);
    }

    private static String safeMessage(Throwable e) {
        if (e == null) return "unknown error";
        String value = e.getMessage();
        return value == null || value.length() == 0 ? e.getClass().getSimpleName() : value;
    }
}
