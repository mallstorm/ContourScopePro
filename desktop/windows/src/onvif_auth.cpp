#include "contour/onvif_auth.hpp"
#include <algorithm>
#include <map>
#include <stdexcept>
#include <cctype>
#include <cstdio>
namespace contour {
namespace{
[[noreturn]] void invalid(){throw std::invalid_argument("ONVIF: неподдерживаемые или неверные параметры авторизации");}
bool ascii(std::string_view x){return std::none_of(x.begin(),x.end(),[](unsigned char c){return c<32||c>=127;});}
bool token_char(char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_';}
std::string lower(std::string_view x){std::string s(x);for(auto& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return s;}
std::string_view strip(std::string_view x){while(!x.empty()&&(x.front()==' '||x.front()=='\t'))x.remove_prefix(1);while(!x.empty()&&(x.back()==' '||x.back()=='\t'))x.remove_suffix(1);return x;}
void wipe(std::string& s){volatile char* p=s.empty()?nullptr:s.data();for(std::size_t i=0;i<s.size();++i)p[i]=0;}
void wipe(CameraBytes& b){volatile std::uint8_t* p=b.empty()?nullptr:b.data();for(std::size_t i=0;i<b.size();++i)p[i]=0;}
template<class T>struct Secret{T& v;~Secret(){wipe(v);}};
std::string quote(std::string_view s){if(!ascii(s))invalid();std::string out="\"";for(char c:s){if(c=='\\'||c=='"')out+='\\';out+=c;}out+='"';return out;}
std::span<const std::uint8_t> bytes(std::string_view s){return{reinterpret_cast<const std::uint8_t*>(s.data()),s.size()};}
std::string hash_hex(CameraHash algo,std::string value,const CameraHasher& h){Secret secret{value};auto digest=h(algo,bytes(value));Secret sec{digest};if(digest.size()!=(algo==CameraHash::md5?16:algo==CameraHash::sha1?20:32))invalid();return camera_hex(digest);}
std::string base64(std::span<const std::uint8_t> b){
    constexpr char table[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";std::string out;
    for(std::size_t i=0;i<b.size();i+=3){unsigned x=unsigned(b[i])<<16;if(i+1<b.size())x|=unsigned(b[i+1])<<8;if(i+2<b.size())x|=b[i+2];
        out+=table[(x>>18)&63];out+=table[(x>>12)&63];out+=i+1<b.size()?table[(x>>6)&63]:'=';out+=i+2<b.size()?table[x&63]:'=';}
    return out;
}
std::string latin1(std::string_view s){
    std::string out;for(std::size_t i=0;i<s.size();){auto c=static_cast<unsigned char>(s[i++]);if(c<0x80){out+=static_cast<char>(c);continue;}if((c!=0xc2&&c!=0xc3)||i==s.size())invalid();auto d=static_cast<unsigned char>(s[i++]);if((d&0xc0)!=0x80)invalid();out+=static_cast<char>(((c&31)<<6)|(d&63));}return out;
}
bool timestamp(std::string_view s){
    if(s.size()!=24||s[4]!='-'||s[7]!='-'||s[10]!='T'||s[13]!=':'||s[16]!=':'||s[19]!='.'||s[23]!='Z')return false;
    for(std::size_t i=0;i<s.size();++i)if(i!=4&&i!=7&&i!=10&&i!=13&&i!=16&&i!=19&&i!=23&&(s[i]<'0'||s[i]>'9'))return false;return true;
}
}
DigestChallenge parse_camera_digest(std::string_view s){
    if(s.size()>8192||s.size()<7||lower(s.substr(0,7))!="digest "||!ascii(s))invalid();s=strip(s.substr(7));std::map<std::string,std::string> values;
    while(!s.empty()){
        std::size_t n=0;while(n<s.size()&&token_char(s[n]))++n;if(!n)invalid();
        auto key=lower(s.substr(0,n));s=strip(s.substr(n));if(s.empty()||s.front()!='=')invalid();s=strip(s.substr(1));std::string val;
        if(!s.empty()&&s.front()=='"'){
            s.remove_prefix(1);bool closed=false;
            while(!s.empty()){char c=s.front();s.remove_prefix(1);if(c=='"'){closed=true;break;}if(c=='\\'){if(s.empty())invalid();c=s.front();s.remove_prefix(1);}val+=c;}
            if(!closed)invalid();
        }else{auto end=s.find_first_of(", \t");val=s.substr(0,end);s=end==std::string_view::npos?std::string_view{}:s.substr(end);}
        if(val.size()>1024||!values.emplace(key,val).second||values.size()>24)invalid();
        s=strip(s);if(s.empty())break;if(s.front()!=',')invalid();s=strip(s.substr(1));if(s.empty())invalid();
    }
    if(!values.contains("realm")||!values.contains("nonce")||values.at("nonce").empty())invalid();
    DigestChallenge d;d.realm=values.at("realm");d.nonce=values.at("nonce");if(values.contains("opaque"))d.opaque=values.at("opaque");
    auto alg=values.contains("algorithm")?lower(values.at("algorithm")):"md5";
    if(alg=="md5"){d.algorithm="MD5";d.hash=CameraHash::md5;}else if(alg=="md5-sess"){d.algorithm="MD5-sess";d.hash=CameraHash::md5;d.session=true;}
    else if(alg=="sha-256"){d.algorithm="SHA-256";d.hash=CameraHash::sha256;}else if(alg=="sha-256-sess"){d.algorithm="SHA-256-sess";d.hash=CameraHash::sha256;d.session=true;}else invalid();
    if(values.contains("qop")){std::string_view q=values.at("qop");bool auth=false;while(!q.empty()){auto comma=q.find(',');if(lower(strip(q.substr(0,comma)))=="auth")auth=true;if(comma==std::string_view::npos)break;q.remove_prefix(comma+1);}if(!auth)invalid();d.qop=true;}
    if(values.contains("charset")){if(lower(values.at("charset"))!="utf-8")invalid();d.utf8=true;}
    if(values.contains("userhash")&&lower(values.at("userhash"))!="false")invalid();
    return d;
}
std::string camera_hex(std::span<const std::uint8_t> b){constexpr char hex[]="0123456789abcdef";std::string out;out.reserve(b.size()*2);for(auto c:b){out+=hex[c>>4];out+=hex[c&15];}return out;}
std::string camera_digest_header(const DigestChallenge& d,std::string_view method,std::string_view target,std::string_view user,std::string_view pass,std::string_view cnonce,const CameraHasher& h,unsigned nonce_count){
    bool http_method=method=="POST"||method=="GET";
    bool rtsp_method=method=="OPTIONS"||method=="DESCRIBE"||method=="SETUP"||method=="PLAY"||method=="GET_PARAMETER"||method=="TEARDOWN";
    if(user.empty()||user.size()>256||pass.size()>4096||!ascii(user)||user.find(':')!=std::string_view::npos||target.empty()||target.size()>2048||!ascii(target)||target.find(' ')!=std::string_view::npos||!ascii(d.realm)||!ascii(d.nonce)||d.nonce.empty()||!ascii(d.opaque)||!h||(!http_method&&!rtsp_method)||(http_method&&target.front()!='/')||(rtsp_method&&!target.starts_with("rtsp://"))||cnonce.size()<8||cnonce.size()>128||!ascii(cnonce)||nonce_count==0)invalid();
    if(d.algorithm!="MD5"&&d.algorithm!="MD5-sess"&&d.algorithm!="SHA-256"&&d.algorithm!="SHA-256-sess")invalid();
    if(d.hash!=(d.algorithm.starts_with("SHA-256")?CameraHash::sha256:CameraHash::md5)||d.session!=d.algorithm.ends_with("-sess"))invalid();
    auto encoded=d.utf8?std::string(pass):latin1(pass);Secret enc{encoded};
    auto a1=hash_hex(d.hash,std::string(user)+":"+d.realm+":"+encoded,h);Secret ha1{a1};
    if(d.session){auto next=hash_hex(d.hash,a1+":"+d.nonce+":"+std::string(cnonce),h);wipe(a1);a1=std::move(next);}
    auto a2=hash_hex(d.hash,std::string(method)+":"+std::string(target),h);Secret ha2{a2};
    char nc_buffer[9]{};if(std::snprintf(nc_buffer,sizeof(nc_buffer),"%08x",nonce_count)!=8)invalid();std::string_view nc(nc_buffer,8);
    auto response=hash_hex(d.hash,a1+":"+d.nonce+":"+(d.qop?std::string(nc)+":"+std::string(cnonce)+":auth:":std::string{})+a2,h);Secret hr{response};
    std::string out="Digest username="+quote(user)+", realm="+quote(d.realm)+", nonce="+quote(d.nonce)+", uri="+quote(target)+", response="+quote(response)+", algorithm="+d.algorithm;
    if(d.qop)out+=", qop=auth, nc="+std::string(nc)+", cnonce="+quote(cnonce);else if(d.session)out+=", cnonce="+quote(cnonce);
    if(!d.opaque.empty())out+=", opaque="+quote(d.opaque);return out;
}
std::string camera_xml_escape(std::string_view v){
    if(v.size()>4096)invalid();std::string out;
    for(unsigned char c:v){if(c<32||c==127)invalid();switch(c){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;case '\'':out+="&apos;";break;default:out+=static_cast<char>(c);}}return out;
}
std::string camera_username_token(std::string_view user,std::string_view password,std::span<const std::uint8_t> nonce,std::string_view created,const CameraHasher& h){
    if(user.empty()){if(!password.empty())invalid();return {};}
    if(user.size()>256||password.size()>4096||nonce.size()!=16||!timestamp(created)||!h)invalid();
    CameraBytes data;data.reserve(nonce.size()+created.size()+password.size());data.insert(data.end(),nonce.begin(),nonce.end());data.insert(data.end(),created.begin(),created.end());data.insert(data.end(),password.begin(),password.end());Secret scrub{data};
    auto digest=h(CameraHash::sha1,data);Secret sec{digest};if(digest.size()!=20)invalid();
    auto encoded=base64(digest);Secret b64{encoded};
    return "<wsse:Security s:mustUnderstand=\"1\" xmlns:wsse=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd\" xmlns:wsu=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd\"><wsse:UsernameToken><wsse:Username>"+camera_xml_escape(user)+"</wsse:Username><wsse:Password Type=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest\">"+encoded+"</wsse:Password><wsse:Nonce EncodingType=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary\">"+base64(nonce)+"</wsse:Nonce><wsu:Created>"+std::string(created)+"</wsu:Created></wsse:UsernameToken></wsse:Security>";
}
}
