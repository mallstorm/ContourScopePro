package ms.contour.scope.net

import android.content.Context
import android.net.ConnectivityManager

/** IPv4-подсеть того же локального подключения, которое показывает «Моя сеть». */
fun localSubnet(context: Context): String =
    context.getSystemService(ConnectivityManager::class.java)?.let { manager ->
        runCatching { findLocalLan(manager)?.subnet }.getOrNull()
    }.orEmpty()
