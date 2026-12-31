package ms.contour.scope.tv

import org.junit.Assert.*
import org.junit.Test
import kotlinx.coroutines.CancellationException

class PlaylistCancellationTest {
    @Test fun cancellationBeforeOpeningNetworkDoesNotReachUrlParser() {
        val cancelled = CancellationException("cancelled")
        val failure = runCatching { TvStore.download("invalid", checkCancelled = { throw cancelled }) }.exceptionOrNull()
        assertSame(cancelled, failure)
    }
}
