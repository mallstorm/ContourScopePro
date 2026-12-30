package ms.contour.scope.net
import org.junit.Assert.*
import org.junit.Test
class GatewayApiDraftTest{
    @Test fun exactObservedGatewayNoCredentialOrDefaultSubstitution(){
        assertEquals("https://192.168.188.22",gatewayApiDraft("192.168.188.22"))
        assertEquals("https://192.168.1.1",gatewayApiDraft(null))
        for(bad in listOf("8.8.8.8","192.168.188.22:8000","https://192.168.188.22","fe80::1","user@192.168.188.22",""))
            assertEquals("",gatewayApiDraft(bad))
    }
}
