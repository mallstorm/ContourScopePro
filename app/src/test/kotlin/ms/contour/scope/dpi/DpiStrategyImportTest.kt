package ms.contour.scope.dpi

import org.junit.Assert.*
import org.junit.Test

class DpiStrategyImportTest {
    @Test fun preservesExactUserCommandsAndDeduplicates() {
        val x = DpiStrategyImport.parse("\uFEFF# comment\r\n-f-1 -n {sni}\r\n-s1+s -r1+s\n-f-1 -n {sni}\n")
        assertEquals(listOf("-f-1 -n {sni}", "-s1+s -r1+s"), x.lines)
        assertEquals(1, x.duplicates)
    }

    @Test fun rejectsPortDaemonShellRatherThanSilentlyChangingLine() {
        for (text in listOf("-p1080 -s1+s", "--ip 0.0.0.0 -s1", "-D -s1", "--contour-block-udp443 -s1", "ciadpi -s1", "-H:{list:demo} -s1", "-s1\u0000")) {
            assertThrows(text, IllegalArgumentException::class.java) { DpiStrategyImport.parse(text) }
        }
    }

    @Test fun enforcesNonemptyBoundedInputs() {
        assertThrows(IllegalArgumentException::class.java) { DpiStrategyImport.parse("# comment\n") }
        assertThrows(IllegalArgumentException::class.java) { DpiStrategyImport.parse((1..257).joinToString("\n") { "-s$it" }) }
        assertThrows(IllegalArgumentException::class.java) { DpiStrategyImport.parse("-n " + "x".repeat(2050)) }
    }
}
