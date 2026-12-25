package ms.contour.scope.ui

import org.junit.Assert.*
import org.junit.Test

class PhaseTimelineTest {
    @Test fun approvedDurationAndOrder() {
        assertEquals(8100L, PhaseTimeline.DURATION_MS)
        assertEquals(0f, PhaseTimeline.progress(-100), .0001f)
        assertEquals(3.4f, PhaseTimeline.progress(9000), .0001f)
        assertTrue(PhaseTimeline.progress(8100) >= 3.4f)
        val ringEnd = 0.70f
        val needleEnd = 1.10f
        val titleStart = 1.38f
        val subtitleStart = 1.78f
        assertTrue(ringEnd < needleEnd && needleEnd < titleStart && titleStart < subtitleStart)
        assertEquals(0f, PhaseTimeline.ease(1.3f, 1.38f, 1.72f), .0001f)
        assertEquals(1f, PhaseTimeline.ease(1.72f, 1.38f, 1.72f), .0001f)
        assertEquals(0.5f, PhaseTimeline.ease(1.55f, 1.38f, 1.72f), .001f)
    }
}
