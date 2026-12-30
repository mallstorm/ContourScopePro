package ms.contour.scope.net
import org.junit.Assert.*
import org.junit.Test
class LiveRtspPathTest {
    @Test fun exactUserSuppliedNumericLocalPath(){
        assertEquals("rtsp://192.168.188.22:8554/live/ch1",LiveServicePolicy.rtspPath("192.168.188.22",8554,"/live/ch1"))
        for(path in listOf("","//192.168.1.1/cam","rtsp://192.168.1.1/","/../camera","/x/./camera","/x?token=secret","/x#fragment","/a%2fb","/host@other","/x\nextra"))
            assertNull(path,LiveServicePolicy.rtspPath("192.168.188.22",8554,path))
        assertNull(LiveServicePolicy.rtspPath("8.8.8.8",554,"/live"))
        assertNull(LiveServicePolicy.rtspPath("192.168.188.22",0,"/live"))
    }
}
