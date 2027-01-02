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

    @Test fun rankBadgeShowsStabilityOnlyForCurrentQualifiedNetworkResult() {
        val activity=Robolectric.buildActivity(ComponentActivity::class.java).setup().visible()
        val current=mutableStateOf(false)
        val score=StrategyScore("-s1",8,10,90,true,true,qualified=true,rounds=3,worstRate=0.8)
        try {
            activity.get().setContent { AppTheme { Column {
                DpiRankBadge(score,1,current.value)
            } } }
            compose.onNodeWithText("№ 1 · кандидат").assertExists()
            compose.onNodeWithText("🥇 Лучшая · 3 прогона").assertDoesNotExist()
            compose.runOnIdle { current.value=true }
            compose.onNodeWithText("🥇 Лучшая · 3 прогона").assertExists()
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
