package ms.contour.scope.uce

/** Notifications name the operation they stop. The old action explicitly remains Stop All. */
internal data class UceStopAction(val scan: Boolean = false, val connection: Boolean = false) {
    companion object {
        const val STOP_SCAN = "ms.contour.scope.uce.STOP_SCAN"
        const val STOP_CONNECTION = "ms.contour.scope.uce.STOP_CONNECTION"
        private const val STOP_ALL_LEGACY = "ms.contour.scope.uce.STOP"
        fun decode(action: String?) = when (action) {
            STOP_SCAN -> UceStopAction(scan = true)
            STOP_CONNECTION -> UceStopAction(connection = true)
            STOP_ALL_LEGACY -> UceStopAction(scan = true, connection = true)
            else -> UceStopAction()
        }
    }
}
