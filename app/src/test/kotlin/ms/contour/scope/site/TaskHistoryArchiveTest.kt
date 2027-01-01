package ms.contour.scope.site

import android.app.Application
import ms.contour.scope.SearchMetricsEngine
import ms.contour.scope.core.TaskCenter
import ms.contour.scope.core.TaskHistoryCodec
import org.junit.Assert.*
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk=[28],application=Application::class)
class TaskHistoryArchiveTest {
    @Test fun historyNeverPersistsSecretsAndInterruptedWorkIsNotActive() {
        val a=TaskCenter.Task(100,TaskCenter.Kind.SITE_AUDIT,"user-defined token",
            "https://private-user:secret-pass@example.test/private?token=secret-query#secret",detail="apikey=private-secret",
            state=TaskCenter.State.RUNNING,startedAt=1000)
        val b=TaskCenter.Task(101,TaskCenter.Kind.KEY_SCAN,"vless://uuid@secret-host","vless://uuid@secret-host",
            state=TaskCenter.State.DONE,startedAt=1000,finishedAt=2000,resultRef="bad-key-secret")
        val encoded=TaskHistoryCodec.encode(listOf(a,b))
        for(secret in listOf("private-user","secret-pass","secret-query","private-secret","secret-host","uuid","bad-key-secret","/private"))assertFalse(encoded.contains(secret))
        val restored=TaskHistoryCodec.decode(encoded,3000)
        assertEquals("example.test",restored[0].target)
        assertEquals(TaskCenter.State.INTERRUPTED,restored[0].state)
        assertFalse(restored[0].active);assertEquals(3000L,restored[0].finishedAt)
        assertEquals(TaskCenter.State.DONE,restored[1].state);assertEquals("",restored[1].resultRef)
    }

    @Test fun cancelledAndStoppingEntriesNeverSurviveHistoryOrLegacyMigration() {
        val cancelled=TaskCenter.Task(901,TaskCenter.Kind.UCE_SCAN,"scanner","",TaskCenter.State.CANCELLED,startedAt=1000)
        val stopping=cancelled.copy(id=902,state=TaskCenter.State.CANCELLING)
        val failed=cancelled.copy(id=903,state=TaskCenter.State.FAILED)
        assertEquals(listOf(903L),TaskHistoryCodec.decode(TaskHistoryCodec.encode(listOf(cancelled,stopping,failed)),3000).map { it.id })
        val legacy="""[{"id":901,"kind":"UCE_SCAN","state":"CANCELLED","started":1000},{"id":902,"kind":"UCE_SCAN","state":"CANCELLING","started":1000},{"id":903,"kind":"UCE_SCAN","state":"FAILED","started":1000}]"""
        assertEquals(listOf(903L),TaskHistoryCodec.decode(legacy,3000).map { it.id })
    }

    @Test fun exactArchivedReportAndPageSpeedSurviveSaveAndReload() {
        val app=RuntimeEnvironment.getApplication()
        val report=Report("https://example.test/page","example.test",123456,true,
            listOf(Section("security","Security",listOf(Check("TLS",Level.WARN,"fixture detail","fix","tech")),60)),
            listOf("Header" to "owned fixture"),88,SiteInfo(123,"TLS",true,null,true,"CMS","server","CDN","DNS"))
        val ref="site:1234567"
        assertTrue(SiteReportArchive.save(app,ref,SiteReportArchive.Snapshot(report,true)))
        val speed=SearchMetricsEngine.PageSpeed().apply{available=true;performance=73;lcpMs=1111.0;inpMs=99.0;cls=0.12}
        SiteReportArchive.updateSpeed(app,ref,report.timestamp,speed,100)
        val older=SearchMetricsEngine.PageSpeed().apply{available=true;performance=10}
        SiteReportArchive.updateSpeed(app,ref,report.timestamp,older,90)
        SiteReportArchive.updateSpeed(app,ref,99999,older,200)
        val archived=requireNotNull(SiteReportArchive.load(app,ref))
        assertEquals(report.target,archived.report.target);assertEquals(report.timestamp,archived.report.timestamp)
        assertEquals(report.score,archived.report.score);assertEquals(report.previousScore,archived.report.previousScore)
        assertEquals("fixture detail",archived.report.sections.single().checks.single().text)
        assertEquals(report.facts,archived.report.facts);assertEquals(true,archived.report.info.sslOk)
        assertNull(archived.report.info.indexable);assertTrue(archived.full)
        assertEquals(73,archived.speed?.performance);assertEquals(1111.0,archived.speed?.lcpMs ?: 0.0,0.01)
        assertNull(SiteReportArchive.load(app,"site:../../private"));assertNull(SiteReportArchive.load(app,"site:999999999"))
        val task=TaskCenter.Task(1,TaskCenter.Kind.SITE_AUDIT,"report","example.test",TaskCenter.State.DONE,
            startedAt=1000,finishedAt=2000,resultRef=ref)
        assertEquals(ref,TaskHistoryCodec.decode(TaskHistoryCodec.encode(listOf(task)),3000).single().resultRef)
    }
}
