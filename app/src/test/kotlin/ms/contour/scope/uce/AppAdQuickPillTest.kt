package ms.contour.scope.uce

import android.app.Application
import android.view.View
import androidx.test.core.app.ApplicationProvider
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [28], application = Application::class, qualifiers = "w393dp-h873dp-xxhdpi")
class AppAdQuickPillTest {
    @Test fun compactPillMeasuredOnlyOneRowAndDetailsExplicit() {
        val context = ApplicationProvider.getApplicationContext<Application>()
        val density = context.resources.displayMetrics.density
        fun dp(n: Int) = (n * density + .5f).toInt()
        val pill = AppAdQuickPill(context,"RUTUBE")
        fun measure(): Pair<Int,Int> {
            pill.root.measure(View.MeasureSpec.makeMeasureSpec(dp(393), View.MeasureSpec.AT_MOST),
                View.MeasureSpec.makeMeasureSpec(dp(873), View.MeasureSpec.AT_MOST))
            return pill.root.measuredWidth to pill.root.measuredHeight
        }
        assertFalse(pill.expanded)
        val collapsed = measure()
        assertTrue("width: ${collapsed.first/density}", collapsed.first <= dp(280))
        assertTrue("height: ${collapsed.second/density}", collapsed.second <= dp(50))
        assertEquals("RUTUBE",pill.handle.text.toString())
        assertEquals("Реклама",pill.ad.text.toString())
        assertEquals("Видео",pill.video.text.toString())
        val c = AppAdQuickEvidence.Comparison(1,1,2,1,1,0,0,listOf(AppAdQuickEvidence.Candidate("possible.example.net",1)))
        pill.showReport(c); assertEquals(collapsed, measure()) // results don't expand the default overlay
        pill.toggle(c); assertTrue(pill.expanded); assertTrue(measure().second > collapsed.second)
        pill.toggle(c); assertFalse(pill.expanded); assertEquals(collapsed,measure())
        pill.busy(true); assertFalse(pill.ad.isEnabled); assertFalse(pill.video.isEnabled)
        pill.busy(false); assertTrue(pill.ad.isEnabled); assertTrue(pill.video.isEnabled)
        println("Compact overlay measured: ${collapsed.first/density} x ${collapsed.second/density} dp")
    }
}
