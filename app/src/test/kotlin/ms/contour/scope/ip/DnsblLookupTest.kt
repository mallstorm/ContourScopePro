package ms.contour.scope.ip

import org.junit.Assert.*
import org.junit.Test

class DnsblLookupTest {
    @Test fun onlyExplicitNxDomainIsClearAndDnsErrorsStayUnknown() {
        fun classify(rcode:Int?,answers:List<String> = emptyList()) =
            DnsblLookup.classify("fixture.test","Fixture",DnsblLookup.Answer(rcode,answers))
        assertEquals(false,classify(3).listed)
        assertEquals(true,classify(0,listOf("127.0.0.2")).listed)
        for (answer in listOf(classify(2),classify(5),classify(null),classify(0),
            classify(0,listOf("127.255.255.254")),classify(0,listOf("203.0.113.2")),
            classify(0,listOf("127.0.0.2","203.0.113.2")),classify(3,listOf("127.0.0.2")))) assertNull(answer.listed)
        assertEquals("SERVFAIL",classify(2).code)
        assertEquals("REFUSED",classify(5).code)
    }

    @Test fun aggregateNeverCallsUnknownResultsClean() {
        fun item(listed:Boolean?)=IpTools.BlacklistEntry("fixture","Fixture",listed,"")
        assertTrue(IpTools.blacklistSummary(listOf(item(false),item(null))).contains("неизвестно: 1"))
        assertTrue(IpTools.blacklistSummary(listOf(item(null))).contains("0/1"))
        assertTrue(IpTools.blacklistSummary(listOf(item(true),item(null))).contains("В списках: 1"))
        assertEquals("Не найден в 2 проверенных списках",IpTools.blacklistSummary(listOf(item(false),item(false))))
    }
}
