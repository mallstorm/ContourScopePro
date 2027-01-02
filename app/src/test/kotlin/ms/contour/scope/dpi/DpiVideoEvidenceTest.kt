package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiVideoEvidenceTest {
    @Test fun actualWallClockVideoProgressAndCdnBytesAreBothRequired() {
        val m=DpiPlaybackMeter()
        for (i in 0..20) m.observe(DpiPlaybackMeter.Sample(i*750L,i*0.75,640,4,true,false,i*22L))
        assertTrue(m.playedMs>=12_000)
        assertFalse(m.confirmed(0))
        assertFalse(m.confirmed(4096))
        assertTrue(m.confirmed(256*1024))
        assertTrue(m.stable(256*1024))
    }
    @Test fun bufferingPausedAdsAndSeekingCannotEarnVideoProof() {
        val m=DpiPlaybackMeter()
        for(i in 0..20)m.observe(DpiPlaybackMeter.Sample(i*750L,i*30.0,640,4,true,false,i*22L))
        assertFalse(m.confirmed(1_000_000))
        for(i in 21..40)m.observe(DpiPlaybackMeter.Sample(i*750L,i*0.75,640,4,true,true,i*22L))
        assertFalse(m.confirmed(1_000_000))
        for(i in 41..60)m.observe(DpiPlaybackMeter.Sample(i*750L,40.0,640,1,true,false,900))
        assertFalse(m.confirmed(1_000_000))
        assertTrue(m.longestStallMs>=2500)
    }
    @Test fun onlyDifferentCanonicalYoutubeClipsAndFreshEvidenceAreAccepted() {
        val id="abcdefghijk"
        assertEquals(id,DpiYoutubeLink.videoId("https://youtu.be/$id"))
        assertEquals(id,DpiYoutubeLink.videoId("https://m.youtube.com/watch?v=$id&x=1"))
        assertEquals(id,DpiYoutubeLink.videoId("https://www.youtube.com/shorts/$id"))
        assertNull(DpiYoutubeLink.videoId("https://youtube.com.evil/watch?v=$id"))
        assertNull(DpiYoutubeLink.videoId("http://youtube.com/watch?v=$id"))
        val now=100_000_000L
        assertFalse(DpiVideoReceipt(2,2,1,100,now).valid)
        val r=DpiVideoReceipt(2,2,512_000,24_000,now)
        assertTrue(r.fresh(now))
        assertFalse(r.fresh(now+7*60*60*1000))
        assertNotEquals(DpiVideoAwards.key("wifi","config","-s1"),DpiVideoAwards.key("mobile","config","-s1"))
    }
    @Test fun ranksAtMostSevenAndActualStableVideoOutranksFastRootResponses() {
        val candidates=(1..10).map { StrategyScore("-s$it",8,10,it.toLong(),true,true,qualified=true,rounds=3,worstRate=0.8) }
        val actual=DpiVideoReceipt(2,2,600_000,30_000,System.currentTimeMillis())
        val scores=DpiVideoAwards.top(candidates,{ if(it.line=="-s10")actual else null },true)
        assertEquals(7,scores.size)
        assertEquals("-s10",scores.first().line)
        assertEquals(3,DpiVideoAwards.rank(scores.first(),actual,true))
        assertEquals(1,DpiVideoAwards.rank(scores[1],null,true))
        assertEquals(0,DpiVideoAwards.rank(scores[1],null,false))
        assertEquals(0,DpiVideoAwards.rank(scores.first().copy(controlOk=false),actual,true))
    }
}
