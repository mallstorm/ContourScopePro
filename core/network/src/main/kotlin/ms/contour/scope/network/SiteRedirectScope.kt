package ms.contour.scope.network

import java.net.URL
import java.util.Locale

/** A website crawl is constrained to the user-selected host, its conventional www alias, and original port
 * (or HTTP:80 to HTTPS:443). It never follows a link to another service as a redirect. */
object SiteRedirectScope {
    private fun host(url:URL)=url.host.lowercase(Locale.ROOT).trimEnd('.').removePrefix("www.")
    private fun port(url:URL)=if(url.port>=0)url.port else url.defaultPort
    @JvmStatic fun valid(url:URL)=url.protocol.lowercase(Locale.ROOT) in setOf("http","https") &&
        url.host.isNotBlank() && url.userInfo==null
    @JvmStatic fun inScope(scope:URL,target:URL):Boolean {
        if(!valid(scope)||!valid(target)||host(scope)!=host(target))return false
        if(scope.protocol.equals("https",true)&&!target.protocol.equals("https",true))return false
        return port(scope)==port(target)||(scope.protocol.equals("http",true)&&port(scope)==80&&
            target.protocol.equals("https",true)&&port(target)==443)
    }
    @JvmStatic fun redirect(scope:URL,current:URL,next:URL):Boolean =
        inScope(scope,next)&&inScope(current,next)
}
