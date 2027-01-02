package ms.contour.scope.dpi

import android.app.Application
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import ms.contour.scope.design.AppTheme
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[35], application=Application::class, qualifiers="w393dp-h700dp-xxhdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
class DpiSearchLookTest {
    @get:Rule val compose = createEmptyComposeRule()
    @Test fun startHasNoDuplicateSearchCardAndTopTabOpensSevenWorkerSlider() {
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        try {
            val vm = androidx.lifecycle.ViewModelProvider(activity.get())[DpiViewModel::class.java]
            vm.changeParallel(7f)
            activity.get().setContent { AppTheme { DpiScreen(vm) } }
            compose.onNodeWithText("Обход блокировок (DPI)").assertExists()
            compose.onNodeWithText("Подбор стратегии").assertDoesNotExist()
            compose.onNodeWithContentDescription("Открыть подбор").assertDoesNotExist()
            compose.onNodeWithText("Подбор",substring=false).assertExists().performClick()
            compose.onNodeWithText("Подбор стратегии").assertExists()
            compose.onNodeWithText("Параллельных стратегий: 7 из 7").assertExists()
            compose.onAllNodes(SemanticsMatcher.keyIsDefined(androidx.compose.ui.semantics.SemanticsActions.SetProgress))[0]
                .performSemanticsAction(androidx.compose.ui.semantics.SemanticsActions.SetProgress) { it(1f) }
            compose.onNodeWithText("Параллельных стратегий: 1 из 7").assertExists()
        } finally { activity.pause().stop().destroy() }
    }

    @Test fun medalDistinguishesNetworkFromRealVideo() {
        val activity=Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        val award=mutableStateOf(1)
        try {
            activity.get().setContent { AppTheme { Column {
                DpiAwardBadge(award.value,if(award.value==3)DpiVideoReceipt(2,2,600_000,24_000,System.currentTimeMillis()) else null,1)
            } } }
            compose.onNodeWithText("🥉 Сеть · 3 прогона").assertExists()
            compose.onNodeWithText("🥇 Видео · 2/2 стабильно").assertDoesNotExist()
            compose.runOnIdle { award.value=3 }
            compose.onNodeWithText("🥇 Видео · 2/2 стабильно").assertExists()
            compose.onNodeWithText("Плеер: 24 с",substring=true).assertExists()
        } finally { activity.pause().stop().destroy() }
    }

    @Test fun liveRejectionShowsActualCauseWithoutApplyEvenWhenNoStrategyPasses() {
        val p = mutableStateOf(SearchProgress(running=true,phase="Быстрый прогон",done=0,total=100))
        val row = mutableStateOf<StrategyScore?>(null)
        val activity = Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        try {
            activity.get().setContent { AppTheme { Column {
                DpiSearchStatus(p.value)
                row.value?.let { DpiRejectedCheck(it) }
            } } }
            compose.onNodeWithText("0 / 100").assertExists()
            compose.runOnIdle {
                p.value = p.value.copy(done=1,checked=1,failedControl=1)
                row.value = StrategyScore("-s1",0,6,0,false,false,listOf("www.apple.com — TLS: тайм-аут"),"Контроль не пройден")
            }
            compose.onNodeWithText("1 / 100").assertExists()
            compose.onNodeWithText("Проверено: 1 · Прошли: 0").assertExists()
            compose.onNodeWithText("www.apple.com — TLS: тайм-аут").assertExists()
            compose.onNodeWithText("-s1").assertExists()
            compose.onNodeWithText("Не доступна для применения").assertExists()
            compose.onAllNodes(hasText("Применить",substring=true)).assertCountEquals(0)
        } finally { activity.pause().stop().destroy() }
    }
}
