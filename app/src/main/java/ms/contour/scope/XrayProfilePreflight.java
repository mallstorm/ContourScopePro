package ms.contour.scope;

import java.net.InetSocketAddress;
import java.net.InetAddress;
import android.net.Network;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.CancellationException;

/**
 * Safe profile preflight that never enters libv2ray.
 *
 * The old UI test used Libv2ray.measureOutboundDelay(). On some devices that
 * native call remained alive after leaving the screen and held the gomobile
 * core, so a later VPN start stalled after HEV_READY while checkVersionX()
 * waited for the same native runtime. This preflight only validates syntax and
 * TCP reachability of the configured endpoint. The full Reality/gRPC/VLESS
 * verification remains the real SOCKS probe performed by HostsVpnService.
 */
public final class XrayProfilePreflight {
    private static final int CONNECT_TIMEOUT_MS = 8000;
    private static final long TOTAL_TIMEOUT_MS = 12000L;
    private static final Object LOCK = new Object();
    private static Attempt active;
    private interface Work { Result call(Attempt attempt) throws Exception; }
    private static final class Attempt {
        volatile boolean cancelled;
        FutureTask<Result> task;
        Socket socket;
    }

    public static final class Result {
        public final String host;
        public final int port;
        public final long delayMs;
        Result(String host, int port, long delayMs) { this.host = host; this.port = port; this.delayMs = delayMs; }
    }

    private XrayProfilePreflight() { }

    public static boolean isRunning() { synchronized (LOCK) { return active != null; } }

    /** Local/system path used by independent loopback fixtures. */
    public static Result check(String endpoint) throws Exception {
        final HostPort target = parseEndpoint(endpoint);
        return runAttempt(attempt -> connect(target, null, attempt));
    }

    /** The service knows its physical underlying network. Never silently fall back to a VPN/default route. */
    public static Result checkOnNetwork(String endpoint, Network network) throws Exception {
        if (network == null) throw new IllegalStateException("Физическая сеть для предпроверки не определена");
        final HostPort target = parseEndpoint(endpoint);
        return runAttempt(attempt -> connect(target, network, attempt));
    }

    // Fixture hook uses exactly the same ownership and cancellation path, without live external sockets.
    static Result checkFixture(String endpoint, Callable<Result> callable) throws Exception {
        parseEndpoint(endpoint);
        return runAttempt(attempt -> callable.call());
    }

    private static Result runAttempt(Work work) throws Exception {
        Attempt attempt = new Attempt();
        attempt.task = new FutureTask<>(() -> work.call(attempt));
        synchronized (LOCK) {
            if (active != null) throw new IllegalStateException("Проверка профиля уже выполняется");
            active = attempt;
        }
        try {
            new Thread(attempt.task, "ContourScopeXrayPreflight").start();
            return attempt.task.get(TOTAL_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        } catch (TimeoutException e) {
            cancel(attempt);
            throw new SocketTimeoutException("Предпроверка сервера превысила 12 секунд");
        } catch (CancellationException e) {
            throw new InterruptedException("Предпроверка отменена");
        } catch (InterruptedException e) {
            cancel(attempt);
            Thread.currentThread().interrupt();
            throw e;
        } catch (ExecutionException e) {
            Throwable cause = e.getCause();
            if (cause instanceof Exception) throw (Exception)cause;
            throw new IllegalStateException(safeMessage(cause), cause);
        } finally {
            synchronized (LOCK) { if (active == attempt) active = null; }
        }
    }

    public static void cancel() {
        Attempt current;
        synchronized (LOCK) { current = active; }
        if (current != null) cancel(current);
    }

    private static void cancel(Attempt attempt) {
        Socket socket;
        synchronized (LOCK) {
            attempt.cancelled = true;
            if (active == attempt) active = null;
            socket = attempt.socket;
            attempt.socket = null;
        }
        attempt.task.cancel(true);
        if (socket != null) try { socket.close(); } catch (Exception ignored) { }
    }

    private static Result connect(HostPort target, Network network, Attempt attempt) throws Exception {
        long started = System.nanoTime();
        InetAddress address = network == null ? InetAddress.getByName(target.host) : network.getByName(target.host);
        if (attempt.cancelled || Thread.currentThread().isInterrupted()) throw new InterruptedException("Предпроверка отменена");
        Socket socket = new Socket();
        try {
            synchronized (LOCK) {
                if (attempt.cancelled || active != attempt) throw new InterruptedException("Предпроверка отменена");
                attempt.socket = socket;
            }
            if (network != null) network.bindSocket(socket);
            socket.connect(new InetSocketAddress(address, target.port), CONNECT_TIMEOUT_MS);
            if (attempt.cancelled) throw new InterruptedException("Предпроверка отменена");
            return new Result(target.host, target.port, TimeUnit.NANOSECONDS.toMillis(System.nanoTime() - started));
        } finally {
            synchronized (LOCK) { if (attempt.socket == socket) attempt.socket = null; }
            try { socket.close(); } catch (Exception ignored) { }
        }
    }

    private static HostPort parseEndpoint(String endpoint) {
        String value = endpoint == null ? "" : endpoint.trim();
        if (value.length() == 0) throw new IllegalArgumentException("В профиле не найден адрес сервера");
        String host;
        int port;
        if (value.startsWith("[")) {
            int end = value.indexOf(']');
            if (end < 0 || end + 2 > value.length() || value.charAt(end + 1) != ':') throw new IllegalArgumentException("Некорректный IPv6 endpoint");
            host = value.substring(1, end);
            port = parsePort(value.substring(end + 2));
        } else {
            int colon = value.lastIndexOf(':');
            if (colon <= 0 || colon == value.length() - 1) throw new IllegalArgumentException("Некорректный endpoint сервера");
            host = value.substring(0, colon).trim();
            port = parsePort(value.substring(colon + 1));
        }
        if (host.length() == 0) throw new IllegalArgumentException("Адрес сервера отсутствует");
        return new HostPort(host, port);
    }

    private static int parsePort(String raw) {
        try {
            int port = Integer.parseInt(raw.trim());
            if (port < 1 || port > 65535) throw new NumberFormatException();
            return port;
        } catch (NumberFormatException e) {
            throw new IllegalArgumentException("Некорректный порт сервера");
        }
    }

    private static String safeMessage(Throwable e) {
        if (e == null) return "unknown error";
        String value = e.getMessage();
        return value == null || value.length() == 0 ? e.getClass().getSimpleName() : value;
    }

    private static final class HostPort {
        final String host;
        final int port;
        HostPort(String host, int port) { this.host = host; this.port = port; }
    }
}
