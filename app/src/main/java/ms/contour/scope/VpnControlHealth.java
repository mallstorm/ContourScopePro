package ms.contour.scope;

import android.content.Context;
import android.content.SharedPreferences;

/** Control HTTPS receipt belongs to the current initialized runtime, never persisted as a new start's success. */
public final class VpnControlHealth {
    public static final String NONE="unknown", PENDING="pending", VERIFIED="verified", FAILED="failed";
    private static final String KEY="controlHealth";
    private VpnControlHealth() {}

    static void reset(Context context, String status) {
        context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY,status).remove("uceVerifiedId").remove("uceVerifiedDelay").remove("uceVerifiedAt").apply();
    }
    static void verified(Context context,String profileId,long delay) {
        context.getSharedPreferences(HostsVpnService.PREFS, Context.MODE_PRIVATE).edit()
            .putString(KEY,VERIFIED).putString("uceVerifiedId",profileId)
            .putLong("uceVerifiedDelay",delay).putLong("uceVerifiedAt",System.currentTimeMillis()).apply();
    }
    public static String read(SharedPreferences prefs) {
        String status=prefs.getString(KEY,NONE);
        if(!HostsVpnService.STATE_ACTIVE.equals(prefs.getString(HostsVpnService.KEY_STATE,HostsVpnService.STATE_OFF)) ||
            HostsVpnService.MODE_BASIC.equals(prefs.getString("mode","")))return NONE;
        if(VERIFIED.equals(status) && (!prefs.contains("uceVerifiedId") ||
            !prefs.getString("profileId","").equals(prefs.getString("uceVerifiedId",""))))return NONE;
        return PENDING.equals(status)||VERIFIED.equals(status)||FAILED.equals(status)?status:NONE;
    }
}
