package ms.contour.scope.dpi

import android.app.Application
import android.app.Notification
import androidx.test.core.app.ApplicationProvider
import ms.contour.scope.R
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class)
class DpiNotificationTest {
    @Test fun localGatewayUsesTransparentContourSymbolAndFriendlyTitle() {
        val ctx = ApplicationProvider.getApplicationContext<Application>()
        val notification = dpiNotification(ctx, "Маршрут через локальный шлюз активен")
        assertEquals(R.drawable.ic_contour_notification, notification.smallIcon.resId)
        assertEquals("Локальный шлюз", notification.extras.getCharSequence(Notification.EXTRA_TITLE).toString())
        assertFalse(notification.extras.getCharSequence(Notification.EXTRA_TEXT).toString().contains("127.0.0.1"))
        assertTrue(notification.actions.any { it.title == "Остановить" })
    }
}
