package ms.contour.scope.proto

import ms.contour.scope.net.LiveFileSocketScope
import ms.contour.scope.net.LocalDiscoveryPolicy
import ms.contour.scope.net.ScopedLanDiscovery
import java.net.URI
import java.io.StringReader
import java.nio.ByteBuffer
import java.nio.charset.CodingErrorAction
import org.xmlpull.v1.XmlPullParser
import org.xmlpull.v1.XmlPullParserFactory

/** No device discovery or descriptor request; only user-selected validated ContentDirectory control. */
internal object LiveDlna {
    private const val SOAP="http://schemas.xmlsoap.org/soap/envelope/"
    private const val DIDL="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/"
    private const val DC="http://purl.org/dc/elements/1.1/"
    data class Entry(val id:String,val title:String,val folder:Boolean,val resource:URI?)
    data class Page(val entries:List<Entry>,val total:Int,val start:Int)
    fun validType(type:String)=type in setOf("urn:schemas-upnp-org:service:ContentDirectory:1","urn:schemas-upnp-org:service:ContentDirectory:2")
    private fun validId(id:String)=id.length in 1..512&&id.none{it.isISOControl()}
    private fun xml(text:String)=text.replace("&","&amp;").replace("<","&lt;").replace(">","&gt;").replace("\"","&quot;").replace("'","&apos;")
    fun read(lease:LiveFileSocketScope,control:URI,type:String,id:String,start:Int):Page{
        require(validType(type)&&validId(id)&&start in 0..1000000)
        val host=requireNotNull(control.host);val port=if(control.port>0)control.port else if(control.scheme=="https")443 else 80
        require(control.scheme in setOf("http","https")&&control.rawUserInfo==null&&control.rawQuery==null&&control.rawFragment==null&&control.rawPath.startsWith("/")&&control.rawPath.length<=512&&control.rawPath==control.normalize().rawPath&&control.rawPath.all{it.code in 33..126})
        val raw=lease.request(host,port)
        try{
            raw.soTimeout=4000
            val socket=if(control.scheme=="https")TlsSockets.upgrade(raw,host,port,4000)else raw
            val body=("<s:Envelope xmlns:s=\"$SOAP\"><s:Body><u:Browse xmlns:u=\"$type\">"+
                "<ObjectID>${xml(id)}</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>$start</StartingIndex><RequestedCount>32</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>").toByteArray(Charsets.UTF_8)
            val h="POST ${control.rawPath} HTTP/1.1\r\nHost: $host:$port\r\nContent-Type: text/xml; charset=utf-8\r\nSOAPACTION: \"$type#Browse\"\r\nContent-Length: ${body.size}\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n"
            lease.check();socket.getOutputStream().apply{write(h.toByteArray(Charsets.US_ASCII));write(body);flush()}
            val response=ScopedLanDiscovery.readHttp(socket.getInputStream(),true,lease.readOwner(),System.nanoTime()+5_000_000_000L)
            require(response.status==200&&response.location==null)
            val page=parse(response.body,type,host,control.scheme=="https",start);lease.check();return page
        }finally{lease.release(raw)}
    }
    private fun parser(text:String):XmlPullParser{
        require(text.length<=65536&&!text.contains("<!DOCTYPE",true)&&!text.contains("<!ENTITY",true))
        return XmlPullParserFactory.newInstance().apply{isNamespaceAware=true}.newPullParser().apply{
            setFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL,false);setInput(StringReader(text))
        }
    }
    fun parse(bytes:ByteArray,type:String,host:String,secure:Boolean,start:Int):Page{
        require(validType(type)&&bytes.size in 1..65536&&start>=0)
        val text=Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT).decode(ByteBuffer.wrap(bytes)).toString()
        val p=parser(text);var result:String?=null;var count:Int?=null;var total:Int?=null;var tags=0;var body=false;var response=false;var seen=false
        while(p.eventType!=XmlPullParser.END_DOCUMENT){
            if(p.eventType==XmlPullParser.START_TAG){
                require(++tags<=2000&&p.depth<=16)
                if(p.depth==1)require(p.name=="Envelope"&&p.namespace==SOAP)
                if(p.depth==2&&p.name=="Body"&&p.namespace==SOAP){require(!body&&!seen);body=true}
                if(body&&p.depth==3){require(!seen&&p.name=="BrowseResponse"&&p.namespace==type);response=true;seen=true}
                if(response&&p.depth==4&&p.namespace in setOf("",type))when(p.name){
                    "Result"->{require(result==null);result=p.nextText()}
                    "NumberReturned"->{require(count==null);count=p.nextText().trim().toIntOrNull()?:error("Некорректное число записей")}
                    "TotalMatches"->{require(total==null);total=p.nextText().trim().toIntOrNull()?:error("Некорректное число записей")}
                }
            }
            if(p.eventType==XmlPullParser.END_TAG){if(p.depth==3)response=false;if(p.depth==2)body=false}
            p.next()
        }
        val entries=parseItems(requireNotNull(result),host,secure);require(seen&&count==entries.size&&entries.size<=32)
        val available=requireNotNull(total);require(available in 0..1000000&&start<=available&&entries.size<=available-start)
        return Page(entries,available,start)
    }
    private fun parseItems(text:String,host:String,secure:Boolean):List<Entry>{
        val p=parser(text);val out=ArrayList<Entry>();var id="";var title="";var folder=false;var resource:URI?=null;var entry=false;var tags=0;var root=false
        while(p.eventType!=XmlPullParser.END_DOCUMENT){
            if(p.eventType==XmlPullParser.START_TAG){
                require(++tags<=2000&&p.depth<=16)
                if(p.depth==1){require(!root&&p.name=="DIDL-Lite"&&p.namespace==DIDL);root=true}
                if(p.depth==2){
                    require(p.namespace==DIDL&&p.name in setOf("container","item")&&out.size<32)
                    id=p.getAttributeValue(null,"id").orEmpty();require(validId(id)&&out.none{it.id==id});folder=p.name=="container";title="";resource=null;entry=true
                }
                if(entry&&p.depth==3&&p.name=="title"&&p.namespace==DC){require(title.isEmpty());title=p.nextText().trim();require(title.length<=512&&title.none{it.isISOControl()})}
                if(entry&&!folder&&p.depth==3&&p.name=="res"&&p.namespace==DIDL){
                    val offered=p.nextText().trim();require(offered.length<=2048)
                    val exact=LocalDiscoveryPolicy.endpoint(offered,host)?.takeIf{!secure||it.scheme=="https"}
                    if(resource==null)resource=exact
                }
            }
            if(p.eventType==XmlPullParser.END_TAG&&p.depth==2&&entry){out.add(Entry(id,title.ifEmpty{id},folder,resource));entry=false}
            p.next()
        }
        require(root&&!entry);return out
    }
}
