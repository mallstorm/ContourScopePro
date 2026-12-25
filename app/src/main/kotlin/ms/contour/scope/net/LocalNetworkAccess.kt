package ms.contour.scope.net

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build

internal object LocalNetworkAccess {
    const val PERMISSION = "android.permission.ACCESS_LOCAL_NETWORK"
    fun required(sdk: Int, target: Int) = sdk >= 37 && target >= 37
    fun allowed(context: Context): Boolean = !required(Build.VERSION.SDK_INT, context.applicationInfo.targetSdkVersion) ||
        context.checkSelfPermission(PERMISSION) == PackageManager.PERMISSION_GRANTED
}
