package ms.contour.scope;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;

/** Ephemeral, service-owned VPN traffic for the general profile. No global UID counters.
 * ABI checked against bundled CI330 arm64 libhev-socks5-tunnel.so SHA256
 * b80d639ba57fb557e05e17a7ecde81eca791cd1af89679adeca705de920287a4:
 * registered TProxyGetStats builds [txPackets, txBytes, rxPackets, rxBytes].
 * HEV upstream tunnel writes to TUN as RX; read from TUN is TX.
 * https://github.com/heiher/hev-socks5-tunnel/blob/main/src/hev-jni.c
 * These count actual packets crossing the bridge, including direct traffic in the tunnel;
 * they are not a claim about internet reachability or application payload.
 */
public final class VpnBridgeTraffic {
    private static final long MAX_SAMPLE_AGE_MS = 12_000L;
    private static Session current;

    private VpnBridgeTraffic() { }

    public static final class Reading {
        public final boolean available;
        public final long upBytesPerSecond, downBytesPerSecond, connectedForMillis;
        public final boolean totalsAvailable;
        public final long upBytesSinceSample, downBytesSinceSample;
        private Reading(boolean available, long up, long down, long connected) { this(available,up,down,connected,false,0,0); }
        private Reading(boolean available, long up, long down, long connected, boolean totals, long totalUp, long totalDown) {
            this.available = available; upBytesPerSecond = up; downBytesPerSecond = down; connectedForMillis = connected;
            totalsAvailable=totals; upBytesSinceSample=totalUp; downBytesSinceSample=totalDown;
        }
    }

    private static final class Session {
        final long ticket, started;
        final int generation;
        final String mode, profile;
        long bridge = -1, lastAt = -1, lastUp, lastDown, upRate, downRate, baselineUp, baselineDown;
        boolean available;
        Session(long ticket, int generation, String mode, String profile, long now) {
            this.ticket = ticket; this.generation = generation; this.mode = mode; this.profile = profile; started = now;
        }
        void resetSample() { bridge = -1; lastAt = -1; available = false; upRate = 0; downRate = 0; }
    }

    static synchronized void transition(long ticket, int generation, String mode, String profile, boolean active, long now) {
        if (ticket <= 0 || now < 0) return;
        if (!active) {
            // Do not clear the state owned by a different concurrent service ticket.
            if (current != null && current.ticket == ticket) current = null;
            return;
        }
        mode = mode == null ? "" : mode;
        profile = profile == null ? "" : profile;
        if (current == null || current.ticket != ticket || current.generation != generation ||
                !current.mode.equals(mode) || !current.profile.equals(profile)) {
            current = new Session(ticket, generation, mode, profile, now);
        }
    }

    static synchronized void clear(long ticket, int generation) {
        if (current != null && current.ticket == ticket && current.generation == generation) current = null;
    }

    static synchronized void sample(long ticket, int generation, long[] snapshot, long now) {
        Session s = current;
        if (s == null || s.ticket != ticket || s.generation != generation || !HostsVpnService.MODE_XRAY.equals(s.mode)) return;
        if (snapshot == null || snapshot.length != 3 || snapshot[0] < 0 || snapshot[1] < 0 || snapshot[2] < 0 || now < s.started) {
            s.resetSample(); return;
        }
        final long epoch = snapshot[0], up = snapshot[1], down = snapshot[2];
        // Reset the baseline for a new bridge/profile or a counter reset; never credit prior traffic.
        if (s.bridge != epoch || s.lastAt < 0 || now <= s.lastAt || up < s.lastUp || down < s.lastDown) {
            s.baselineUp=up; s.baselineDown=down;
        }
        if (s.bridge == epoch && s.lastAt >= 0 && now > s.lastAt &&
                now - s.lastAt <= MAX_SAMPLE_AGE_MS && up >= s.lastUp && down >= s.lastDown) {
            s.upRate = rate(up - s.lastUp, now - s.lastAt);
            s.downRate = rate(down - s.lastDown, now - s.lastAt);
            s.available = true;
        } else {
            s.available = false; s.upRate = 0; s.downRate = 0;
        }
        s.bridge = epoch; s.lastAt = now; s.lastUp = up; s.lastDown = down;
    }

    private static long rate(long delta, long millis) {
        // Double arithmetic avoids a long overflow in delta * 1000; saturate at Long.MAX_VALUE.
        return Math.max(0L, (long)(delta * 1000.0 / millis));
    }

    public static Reading read(Context context) { return readAt(context, SystemClock.elapsedRealtime()); }

    static synchronized Reading readAt(Context context, long now) {
        Session s = current;
        if (s == null || now < s.started) return new Reading(false, 0, 0, -1);
        SharedPreferences p = context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE);
        if (!HostsVpnService.STATE_ACTIVE.equals(p.getString(HostsVpnService.KEY_STATE, "")) ||
                !p.getBoolean("active", false) || !s.mode.equals(p.getString("mode", "")) ||
                !s.profile.equals(p.getString("profileId", ""))) return new Reading(false, 0, 0, -1);
        boolean freshCounters = s.bridge >= 0 && s.lastAt >= 0 && now >= s.lastAt && now - s.lastAt <= MAX_SAMPLE_AGE_MS;
        boolean currentRate = s.available && freshCounters;
        return new Reading(currentRate, currentRate ? s.upRate : 0, currentRate ? s.downRate : 0, now - s.started,
                freshCounters, freshCounters ? s.lastUp-s.baselineUp : 0, freshCounters ? s.lastDown-s.baselineDown : 0);
    }
}
