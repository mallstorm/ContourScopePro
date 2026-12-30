package ms.contour.scope.client

import org.junit.Assert.*
import org.junit.Test

class LiveFilePickerGateTest{
    private class State{
        var now=100L;var generation=7L;var current=true;var idle=true
        val changes=mutableListOf<Boolean>()
        val gate=LiveFilePickerGate({now},{generation},{current},{idle},{changes.add(it)})
    }
    @Test fun oneIdlePickerResumesExactReceiptAndOneRemoteOperation(){
        val s=State();val g=s.gate
        val ticket=g.begin(LiveFilePickerGate.Kind.DOWNLOAD,"/current/owned.txt")!!
        assertEquals(7L,ticket.generation);assertEquals(90100L,ticket.deadline)
        assertNull(g.begin(LiveFilePickerGate.Kind.UPLOAD,"/other"))
        assertTrue(g.suspendOnce())
        assertFalse(g.receive(ticket.copy(),"content://fixture/document/foreign"))
        assertTrue(g.receive(ticket,"content://fixture/document/owned"))
        assertFalse(g.receive(ticket,"content://fixture/document/other"))
        assertNull(g.take(ticket,false));assertTrue(g.waiting(ticket))
        val receipt=g.take(ticket,true)!!
        assertEquals("/current/owned.txt",receipt.ticket.remoteTarget);assertEquals("content://fixture/document/owned",receipt.uri)
        assertNull(g.take(ticket,true));assertNull(g.begin(LiveFilePickerGate.Kind.UPLOAD,"/other"))
        assertFalse(g.usable(receipt,false));assertTrue(g.usable(receipt,true))
        assertTrue(g.startRemote(receipt,true));assertFalse(g.startRemote(receipt,true))
        s.now=ticket.deadline+1000;assertFalse(g.expired());assertTrue(g.active(receipt,true))
        g.finish(receipt);assertFalse(g.active(receipt,true));assertEquals(listOf(true,false),s.changes)
    }
    @Test fun noSuspensionDuringRemoteWorkAndSecondStopInvalidates(){
        val s=State();val g=s.gate
        s.idle=false;assertNull(g.begin(LiveFilePickerGate.Kind.UPLOAD,"/"))
        s.idle=true;val t=g.begin(LiveFilePickerGate.Kind.UPLOAD,"/folder")!!
        assertTrue(g.suspendOnce());assertFalse(g.suspendOnce());assertTrue(g.expired())
        assertFalse(g.receive(t,"content://fixture/document/owned"));assertNull(g.take(t,true))
        assertNull(g.begin(LiveFilePickerGate.Kind.UPLOAD,"/folder"));g.cancelAll()
        val fresh=g.begin(LiveFilePickerGate.Kind.UPLOAD,"/folder")!!
        assertTrue(g.receive(fresh,"content://fixture/document/new"));val receipt=g.take(fresh,true)!!
        assertTrue(g.startRemote(receipt,true));assertFalse(g.suspendOnce());assertFalse(g.active(receipt,true));assertTrue(g.expired())
    }
    @Test fun deadlineGenerationAndObservedScopeDriftNeverRevive(){
        val s=State();val g=s.gate
        val old=g.begin(LiveFilePickerGate.Kind.DOWNLOAD,"/owned")!!
        assertTrue(g.suspendOnce());s.current=false;assertTrue(g.expired());s.current=true
        assertFalse(g.receive(old,"content://fixture/document/owned"));assertNull(g.take(old,true));g.cancelAll()
        val timed=g.begin(LiveFilePickerGate.Kind.DOWNLOAD,"/owned")!!
        s.now=timed.deadline+1;assertTrue(g.expired());s.now=100
        assertFalse(g.receive(timed,"content://fixture/document/owned"));g.cancelAll()
        val changed=g.begin(LiveFilePickerGate.Kind.DOWNLOAD,"/owned")!!
        s.generation++;assertFalse(g.receive(changed,"content://fixture/document/owned"));assertTrue(g.expired());g.cancelAll()
        val received=g.begin(LiveFilePickerGate.Kind.DOWNLOAD,"/owned")!!
        assertTrue(g.receive(received,"content://fixture/document/owned"));val receipt=g.take(received,true)!!
        s.current=false;assertFalse(g.startRemote(receipt,true));s.current=true;assertFalse(g.startRemote(receipt,true))
    }
    @Test fun cancelledOrForeignDocumentCannotReleaseRemoteAction(){
        val s=State();val g=s.gate
        for(uri in listOf(null,"file:///tmp/owned","https://example.invalid/owned","content://fixture","content://user@fixture/document/a","content://fixture/document/a#fragment")){
            val t=g.begin(LiveFilePickerGate.Kind.UPLOAD,"/folder")!!
            assertFalse(g.receive(t,uri));assertNull(g.take(t,true))
        }
        assertEquals("safe name.txt",LiveFilePickerGate.safeName("safe name.txt"))
        for(name in listOf(".","..","../outside","folder/file","folder\\file","bad\nname",""))assertNull(LiveFilePickerGate.safeName(name))
    }
}
