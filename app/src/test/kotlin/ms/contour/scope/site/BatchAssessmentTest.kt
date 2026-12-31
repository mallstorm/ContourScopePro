package ms.contour.scope.site

import org.junit.Assert.*
import org.junit.Test

class BatchAssessmentTest {
    @Test fun onlyAnActuallyReadSuccessfulPageCountsUp() {
        assertTrue(BatchAssessment.usable(true,200,true,""))
        for(code in listOf(301,302,403,404,429,503,0))assertFalse(BatchAssessment.usable(true,code,true,""))
        assertFalse(BatchAssessment.usable(true,200,false,""))
        assertFalse(BatchAssessment.usable(true,200,true,"Переход не разрешён"))
        assertFalse(BatchAssessment.usable(false,200,true,""))
        assertEquals("Сервер ответил HTTP 403",BatchAssessment.reason(true,403,true,""))
        assertTrue(BatchAssessment.reason(true,302,false,"").contains("перенаправление"))
    }
}
