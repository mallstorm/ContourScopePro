package ms.contour.scope.dpi

import android.app.Application
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class DpiFeedbackTest {
    @Test fun restartNoticeIsDerivedFromLivePhase() {
        val starting = DpiState(DpiPhase.STARTING, message = "Перезапуск byedpi…")
        assertEquals("Перезапуск byedpi…", dpiStrategyRuntimeMessage(starting))
        assertNull(dpiStrategyRuntimeMessage(starting.copy(phase = DpiPhase.RUNNING)))
        assertNull(dpiStrategyRuntimeMessage(starting.copy(phase = DpiPhase.STOPPED)))
        assertEquals("Контроль не пройден", dpiStrategyRuntimeMessage(starting.copy(
            phase = DpiPhase.ERROR, message = "Контроль не пройден")))
    }

    @Test fun manualStartOrStopRetiresOldNoticeAndPendingAutoStart() {
        val vm = DpiViewModel(ApplicationProvider.getApplicationContext<Application>())
        vm.note = "Перезапускаю локальный движок"
        vm.requestStart = true
        vm.manualLifecycleAction()
        assertEquals("", vm.note)
        assertFalse(vm.requestStart)
        vm.note = "Стратегия проверена"
        vm.manualLifecycleAction()
        assertEquals("", vm.note)
    }
}
