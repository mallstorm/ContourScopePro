package ms.contour.scope.uce

import org.junit.Assert.*
import org.junit.Test

class AppServiceChecksTest {
    @Test fun knownServicesAreProbedOnTheCardRoute() {
        val youtube = AppRoute("com.google.android.youtube", "YouTube")
        val chat = AppRoute("com.openai.chatgpt", "ChatGPT")
        val unknown = AppRoute("com.example.unknown", "Unknown")
        assertEquals("YouTube", AppServiceChecks.targets(youtube).single().name)
        assertTrue(AppServiceChecks.targets(unknown).isEmpty())
        val plan = AppServiceChecks.plan(listOf(youtube, chat), listOf(listOf(youtube.id), listOf(chat.id)), emptyList())
        assertEquals(listOf("YouTube", "ChatGPT"), plan.map { it.single().name })
    }

    @Test fun preferenceRequiresFreshPositiveServiceEvidenceOnSameNetwork() {
        val route = AppRoute("com.google.android.youtube", "YouTube")
        val t = AppServiceChecks.targets(route).single()
        val now = 10_000L
        ServiceQuality.begin("wifi-a")
        ServiceQuality.record("wifi-a", 1, ServiceSample(t, 200, 100, now))
        ServiceQuality.record("wifi-a", 2, ServiceSample(t, 403, 1, now))
        assertTrue(ServiceQuality.preference("wifi-a", 1, listOf(t), now) > 0)
        assertEquals(0, ServiceQuality.preference("wifi-a", 2, listOf(t), now))
        assertEquals(0, ServiceQuality.preference("wifi-b", 1, listOf(t), now))
        assertEquals(0, ServiceQuality.preference("wifi-a", 1, listOf(t), now + 16 * 60_000))
        ServiceQuality.begin("wifi-b")
        assertEquals(0, ServiceQuality.preference("wifi-b", 1, listOf(t), now))
    }
}
