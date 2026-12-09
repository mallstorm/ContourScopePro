package ms.contour.scope

import android.app.Application
import android.graphics.Bitmap
import android.graphics.Canvas
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import ms.contour.scope.design.AppTheme
import ms.contour.scope.nav.AppState
import ms.contour.scope.nav.Tab
import ms.contour.scope.ui.BottomBar4
import ms.contour.scope.ui.HomeScreen
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], application = Application::class, qualifiers = "w360dp-h800dp-xhdpi")
class ConsoleUiTest {
    @get:Rule val compose = createEmptyComposeRule()

    @Test fun mainConsoleKeepsRoutingAndItsFourDestinations() {
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        val state = AppState()
        var shade by mutableStateOf(1f)
        var selected by mutableStateOf(Tab.HOME)
        try {
            activity.get().setContent {
                AppTheme(shade = shade) {
                    Column(Modifier.fillMaxSize()) {
                        Box(Modifier.weight(1f).fillMaxWidth()) { HomeScreen(state) }
                        BottomBar4(selected, 2) { selected = it }
                    }
                }
            }
            compose.onNodeWithText("Маршрутизация").assertIsDisplayed().performClick()
            compose.runOnIdle { assertEquals("keys", state.route) }
            compose.onNodeWithText("Главная").assertIsSelected()
            compose.onNodeWithText("Задачи").assertIsDisplayed().performClick()
            compose.onNodeWithText("Задачи").assertIsSelected()
            compose.onNodeWithText("Данные").assertIsDisplayed()
            compose.onNodeWithText("Инструменты").assertIsDisplayed()
            snapshot("console-home-light", activity.get())
            compose.runOnIdle { shade = 0f }
            compose.onNodeWithText("Маршрутизация").assertIsDisplayed()
            snapshot("console-home-dark", activity.get())
        } finally {
            activity.pause().stop().destroy()
        }
    }

    private fun snapshot(name: String, activity: ComponentActivity) {
        val dir = System.getProperty("contour.ui.snapshots") ?: return
        val file = File(dir, "$name.png").apply { parentFile?.mkdirs() }
        compose.runOnIdle {
            val view = activity.window.decorView
            val bitmap = Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)
            try {
                view.draw(Canvas(bitmap))
                file.outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }
            } finally {
                bitmap.recycle()
            }
        }
    }
}
