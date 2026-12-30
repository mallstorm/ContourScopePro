package ms.contour.scope.proto

import org.xmlpull.v1.XmlPullParser
import org.xmlpull.v1.XmlPullParserFactory
import java.net.URI
import java.net.URLDecoder
import java.nio.ByteBuffer
import java.nio.charset.CodingErrorAction
import java.io.IOException
import java.io.StringReader

/** Strict current WebDAV resource paths; never turn a foreign href into a local path. */
internal object LiveWebDavListing{
    fun path(raw:String,root:String):String{
        require(raw.startsWith("/")&&"//" !in raw&&raw.length<=4096&&raw.none{it.isISOControl()||it=='\\'}&&raw.split('/').none{it=="."||it==".."})
        require(root.startsWith("/")&&"//" !in root&&root.length<=4096&&root.none{it.isISOControl()||it=='\\'}&&root.split('/').none{it=="."||it==".."})
        val base=root.trimEnd('/')
        require(base.isEmpty()||raw.trimEnd('/')==base||raw.startsWith("$base/"))
        return raw
    }
    fun href(raw:String,host:String,port:Int,tls:Boolean,root:String,parent:String):String?=runCatching{
        require(raw.length in 1..8192&&raw.none{it.isISOControl()})
        val uri=URI(raw);require(uri.rawUserInfo==null&&uri.rawQuery==null&&uri.rawFragment==null)
        if(uri.isAbsolute){val scheme=if(tls)"https" else "http";require(uri.scheme==scheme&&uri.host==host&&uri.port!=0&&(uri.rawAuthority==host||uri.rawAuthority=="$host:${uri.port}")&&(if(uri.port>0)uri.port else if(tls)443 else 80)==port)}
        else require(uri.rawAuthority==null)
        val encoded=uri.rawPath?:error("Путь отсутствует")
        require(!Regex("%(?:2f|5c)",RegexOption.IGNORE_CASE).containsMatchIn(encoded))
        val decoded=URLDecoder.decode(encoded.replace("+","%2B"),"UTF-8");require('\uFFFD' !in decoded&&!Regex("%[0-9A-Fa-f]{2}").containsMatchIn(decoded))
        path(decoded,root);val base=parent.trimEnd('/')
        if(decoded.trimEnd('/')==base)return@runCatching decoded
        require(decoded.startsWith("$base/")&&decoded.removePrefix("$base/").trimEnd('/').let{it.isNotEmpty()&&'/' !in it})
        decoded
    }.getOrNull()
    private fun success(value:String)=Regex("^HTTP/[0-9](?:\\.[0-9])? 2[0-9]{2}(?: .*)?$").matches(value.trim())
    fun parse(body:ByteArray,host:String,port:Int,tls:Boolean,root:String,parent:String):List<RemoteItem>{
        if(body.size>8388608)throw IOException("Слишком большой WebDAV-ответ")
        val xml=Charsets.UTF_8.newDecoder().onMalformedInput(CodingErrorAction.REPORT).onUnmappableCharacter(CodingErrorAction.REPORT).decode(ByteBuffer.wrap(body)).toString()
        require(!xml.contains("<!DOCTYPE",true)&&!xml.contains("<!ENTITY",true))
        val parser=XmlPullParserFactory.newInstance().apply{isNamespaceAware=true}.newPullParser()
        parser.setFeature(XmlPullParser.FEATURE_PROCESS_DOCDECL,false);parser.setInput(StringReader(xml))
        val out=linkedMapOf<String,RemoteItem>();var tags=0;var inResponse=false;var inPropstat=false;var inResource=false
        var target:String?=null;var name="";var directory=false;var size=0L;var good=false
        var candidateName="";var candidateDir=false;var candidateSize=0L;var candidateGood=false
        while(parser.eventType!=XmlPullParser.END_DOCUMENT){
            val depth=parser.depth;val local=parser.name.orEmpty();val dav=parser.namespace=="DAV:"
            if(parser.eventType==XmlPullParser.START_TAG){
                require(++tags<=100000&&depth<=32)
                if(depth==1)require(dav&&local=="multistatus")
                if(dav&&depth==2&&local=="response"){require(!inResponse);inResponse=true;target=null;name="";directory=false;size=0;good=false}
                if(inResponse&&dav&&depth==3&&local=="href"){require(target==null);target=href(parser.nextText().trim(),host,port,tls,root,parent)?:throw IOException("Чужой или недопустимый WebDAV-путь")}
                if(inResponse&&dav&&depth==3&&local=="status")good=good||success(parser.nextText())
                if(inResponse&&dav&&depth==3&&local=="propstat"){inPropstat=true;candidateName="";candidateDir=false;candidateSize=0;candidateGood=false}
                if(inPropstat&&dav&&depth==4&&local=="status")candidateGood=success(parser.nextText())
                if(inPropstat&&dav&&depth==5&&local=="displayname"){candidateName=parser.nextText().trim();require(candidateName.length<=255&&candidateName.none{it.isISOControl()})}
                if(inPropstat&&dav&&depth==5&&local=="getcontentlength")candidateSize=parser.nextText().trim().toLongOrNull()?.takeIf{it>=0}?:0
                if(inPropstat&&dav&&depth==5&&local=="resourcetype")inResource=true
                if(inResource&&dav&&depth==6&&local=="collection")candidateDir=true
            }else if(parser.eventType==XmlPullParser.END_TAG){
                if(dav&&depth==5&&local=="resourcetype")inResource=false
                if(dav&&depth==3&&local=="propstat"){
                    if(candidateGood){good=true;if(candidateName.isNotBlank())name=candidateName;directory=directory||candidateDir;size=maxOf(size,candidateSize)}
                    inPropstat=false;inResource=false
                }
                if(dav&&depth==2&&local=="response"){
                    val item=target?:throw IOException("WebDAV-ответ без пути")
                    if(item.trimEnd('/')!=parent.trimEnd('/')){
                        if(!good)throw IOException("Сервер не подтвердил запись WebDAV")
                        val key=item.trimEnd('/');require(key !in out&&out.size<10000)
                        out[key]=RemoteItem(name.ifBlank{key.substringAfterLast('/')},item,directory,size)
                    }
                    inResponse=false
                }
            }
            parser.next()
        }
        return out.values.toList()
    }
}
