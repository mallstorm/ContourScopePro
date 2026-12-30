package ms.contour.scope.client

/** One explicit document-provider round trip for an otherwise idle live file session.
 * The picker may stop the Activity once; the receipt never authorizes other I/O.
 * No URI is retained beyond this in-memory operation or persisted as a grant.
 */
class LiveFilePickerGate internal constructor(
    private val now:()->Long,private val generation:()->Long,private val current:()->Boolean,
    private val canStart:()->Boolean,private val pendingChanged:(Boolean)->Unit={}
){
    enum class Kind{UPLOAD,DOWNLOAD}
    data class Ticket internal constructor(val serial:Long,val generation:Long,val kind:Kind,val remoteTarget:String,val deadline:Long)
    data class Receipt internal constructor(val ticket:Ticket,val uri:String)
    private data class Slot(val ticket:Ticket,var suspended:Boolean=false,var uri:String?=null)
    private var serial=0L
    private var slot:Slot?=null
    private var claimed:Receipt?=null
    private var remoteStarted=false
    private var unsafe=false
    private fun valid(ticket:Ticket):Boolean{
        if(unsafe)return false
        val okay=ticket.generation==generation()&&now()<=ticket.deadline&&current()
        if(!okay)unsafe=true
        return okay
    }
    private fun clear(){slot=null;pendingChanged(false)}
    @Synchronized fun begin(kind:Kind,target:String):Ticket?{
        if(unsafe||slot!=null||claimed!=null||!current()||!canStart()||target.isBlank()||target.length>4096||target.any{it.isISOControl()})return null
        val ticket=Ticket(++serial,generation(),kind,target,now()+90000L)
        slot=Slot(ticket);pendingChanged(true);return ticket
    }
    /** Only the first stop caused by the explicit picker is eligible. */
    @Synchronized fun suspendOnce():Boolean{
        val state=slot?:run{if(claimed!=null)unsafe=true;return false}
        if(state.suspended||state.uri!=null||!valid(state.ticket)){unsafe=true;return false}
        state.suspended=true;return true
    }
    @Synchronized fun receive(ticket:Ticket,uri:String?):Boolean{
        val state=slot?:return false
        if(state.ticket!==ticket||state.uri!=null)return false
        if(!valid(ticket)||uri==null||!contentUri(uri)){clear();return false}
        state.uri=uri;return true
    }
    /** Result callbacks can be delivered at ON_START; consume only after RESUMED. */
    @Synchronized fun take(ticket:Ticket,resumed:Boolean):Receipt?{
        val state=slot?:return null
        if(state.ticket!==ticket)return null
        if(!valid(ticket)){clear();return null}
        if(!resumed)return null
        val uri=state.uri?:return null
        slot=null;remoteStarted=false;return Receipt(ticket,uri).also{claimed=it}
    }
    @Synchronized fun waiting(ticket:Ticket)=slot?.ticket===ticket
    @Synchronized fun expired()=unsafe||(slot?.ticket?.let{!valid(it)}?:false)||(!remoteStarted&&(claimed?.ticket?.let{!valid(it)}?:false))
    @Synchronized fun cancel(ticket:Ticket){if(slot?.ticket===ticket)clear()}
    @Synchronized fun cancelAll(){if(slot!=null||claimed!=null){slot=null;claimed=null;remoteStarted=false;pendingChanged(false)};unsafe=false}
    @Synchronized fun finish(receipt:Receipt){if(claimed===receipt){claimed=null;remoteStarted=false;pendingChanged(false)}}
    /** Guard before each content-provider open and remote operation. */
    @Synchronized fun usable(receipt:Receipt,resumed:Boolean)=claimed===receipt&&!remoteStarted&&resumed&&valid(receipt.ticket)&&contentUri(receipt.uri)
    @Synchronized fun startRemote(receipt:Receipt,resumed:Boolean):Boolean{
        if(!usable(receipt,resumed))return false
        remoteStarted=true;return true
    }
    @Synchronized fun active(receipt:Receipt,resumed:Boolean):Boolean{
        if(claimed!==receipt||!remoteStarted||!resumed||unsafe)return false
        val okay=receipt.ticket.generation==generation()&&current()
        if(!okay)unsafe=true
        return okay
    }
    companion object{
        internal fun contentUri(raw:String):Boolean{
            if(raw.length !in 1..8192||raw.any{it.isISOControl()})return false
            return runCatching{val uri=java.net.URI(raw);uri.scheme=="content"&&!uri.rawAuthority.isNullOrBlank()&&uri.rawUserInfo==null&&uri.rawFragment==null&&!uri.rawPath.isNullOrBlank()}.getOrDefault(false)
        }
        internal fun safeName(raw:String):String?=raw.takeIf{it.length in 1..255&&it!="."&&it!=".."&&it.none{c->c=='/'||c=='\\'||c.isISOControl()}}
    }
}
