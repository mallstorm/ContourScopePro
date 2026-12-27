#include "contour/onvif_win.hpp"
#include "contour/camera_player_win.hpp"
#include "contour/device_xml_win.hpp"
#include "contour/device_http_win.hpp"
#include "contour/onvif_crypto_win.hpp"
#include "contour/platform.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <chrono>
#include <set>
#include <stdexcept>
#include <algorithm>
namespace contour {
namespace {
constexpr std::string_view device_ns="http://www.onvif.org/ver10/device/wsdl",media1="http://www.onvif.org/ver10/media/wsdl",media2="http://www.onvif.org/ver20/media/wsdl",schema="http://www.onvif.org/ver10/schema",soap12="http://www.w3.org/2003/05/soap-envelope",soap11="http://schemas.xmlsoap.org/soap/envelope/";
using Clock=std::chrono::steady_clock;
struct Unsupported:std::runtime_error{Unsupported():std::runtime_error("Камера не поддерживает операцию ONVIF"){}};
struct Auth:std::runtime_error{Auth():std::runtime_error("Камера отклонила авторизацию; проверьте данные и время камеры"){}};
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());}
struct Secret{std::string& s;~Secret(){wipe(s);}};
void check(std::stop_token stop,Clock::time_point deadline){if(stop.stop_requested())throw std::runtime_error("Отменено");if(Clock::now()>deadline)throw std::runtime_error("ONVIF: превышен бюджет времени");}
std::string route(const DeviceUrl& base){
    WSADATA wsa{};if(WSAStartup(MAKEWORD(2,2),&wsa))throw std::runtime_error("ONVIF: Winsock недоступен");struct Wsa{~Wsa(){WSACleanup();}} cleanup;
    SOCKADDR_INET dest{},source{};dest.Ipv4.sin_family=AF_INET;if(InetPtonA(AF_INET,base.host.c_str(),&dest.Ipv4.sin_addr)!=1)throw std::runtime_error("ONVIF: неверный IPv4");
    MIB_IPFORWARD_ROW2 row{};if(GetBestRoute2(nullptr,0,nullptr,&dest,0,&row,&source)!=NO_ERROR||source.si_family!=AF_INET)throw std::runtime_error("ONVIF: маршрут камеры недоступен");
    return std::to_string(row.InterfaceIndex)+":"+std::to_string(ntohl(source.Ipv4.sin_addr.S_un.S_addr))+":"+std::to_string(ntohl(row.NextHop.Ipv4.sin_addr.S_un.S_addr));
}
std::string field(const DeviceXml& x,const DeviceXmlNode& n,std::string_view ns,std::string_view name,std::size_t cap=4096){
    auto f=x.child(n,ns,name);if(!f)return {};if(!f->children.empty()||f->text.size()>cap)throw std::runtime_error("ONVIF: неверное XML поле");return trim(f->text);
}
std::string local_qname(std::string_view s){auto i=s.rfind(':');return std::string(s.substr(i==std::string_view::npos?0:i+1));}
[[noreturn]] void fault(const DeviceXml& x,const DeviceXmlNode& n,std::string_view ns){
    std::vector<std::string> codes;
    if(ns==soap12){auto code=x.child(n,ns,"Code");for(unsigned i=0;code&&i<8;++i){auto v=field(x,*code,ns,"Value",256);if(!v.empty())codes.push_back(local_qname(v));code=x.child(*code,ns,"Subcode");}}
    else {auto v=field(x,n,"","faultcode",256);if(!v.empty())codes.push_back(local_qname(v));}
    for(auto& c:codes)if(c=="NotAuthorized"||c=="FailedAuthentication")throw Auth{};
    for(auto& c:codes)if(c=="ActionNotSupported"||c=="OptionalActionNotImplemented")throw Unsupported{};
    throw std::runtime_error("ONVIF: камера вернула SOAP Fault");
}
const DeviceXmlNode& response(const DeviceXml& x,std::string_view ns,std::string_view action){
    auto& root=x.root();if(root.name!="Envelope"||(root.ns!=soap12&&root.ns!=soap11))throw std::runtime_error("ONVIF: неверный SOAP Envelope");
    auto body=x.child(root,root.ns,"Body");if(!body||body->children.size()!=1)throw std::runtime_error("ONVIF: неверный SOAP Body");
    auto& node=x.node(body->children.front());if(node.ns==root.ns&&node.name=="Fault")fault(x,node,root.ns);
    if(node.ns!=ns||node.name!=std::string(action)+"Response")throw std::runtime_error("ONVIF: неверная операция SOAP");return node;
}
DeviceXml request(const DeviceUrl& url,std::string_view ns,std::string_view action,std::string_view inner,std::string_view user,std::string_view password,std::stop_token stop,Clock::time_point deadline){
    if(ns!=device_ns&&ns!=media1&&ns!=media2)throw std::invalid_argument("ONVIF: недопустимое пространство имён");
    if(action!="GetDeviceInformation"&&action!="GetCapabilities"&&action!="GetServices"&&action!="GetProfiles"&&action!="GetStreamUri")throw std::invalid_argument("ONVIF: только чтение");
    std::string auth;Secret wipe_auth{auth};
    for(unsigned attempt=0;attempt<2;++attempt){
        check(stop,deadline);auto nonce=camera_nonce();
        auto security=camera_username_token(user,password,nonce,camera_utc(),camera_cng_hash);Secret wipe_security{security};
        std::string payload="<s:Envelope xmlns:s=\""+std::string(soap12)+"\" xmlns:d=\""+std::string(ns)+"\" xmlns:tt=\""+std::string(schema)+"\"><s:Header>"+security+"</s:Header><s:Body><d:"+std::string(action)+">"+std::string(inner)+"</d:"+std::string(action)+"></s:Body></s:Envelope>";Secret wipe_payload{payload};
        auto reply=device_http(url,"POST",std::string(ns)+"/"+std::string(action),payload,stop,auth,512*1024,true);check(stop,deadline);
        if(reply.status==401){
            if(attempt||user.empty()||reply.authenticate.empty())throw Auth{};
            try{auto challenge=parse_camera_digest(reply.authenticate);auth=camera_digest_header(challenge,"POST",url.target,user,password,camera_hex(camera_nonce()),camera_cng_hash);}
            catch(const std::exception&){throw Auth{};}continue;
        }
        if(reply.status==403)throw Auth{};
        if(reply.status==404||reply.status==405)throw Unsupported{};
        if(reply.body.empty())throw std::runtime_error("ONVIF: устройство не вернуло XML (HTTP "+std::to_string(reply.status)+")");
        auto doc=DeviceXml::parse(reply.body,512*1024);(void)response(doc,ns,action);
        if(reply.status<200||reply.status>=300)throw std::runtime_error("ONVIF: HTTP "+std::to_string(reply.status));
        return doc;
    }throw Auth{};
}
std::string rewrite_any(const DeviceUrl& base,std::string advertised){
    auto sep=advertised.find("://");if(sep==std::string::npos)throw std::invalid_argument("ONVIF: адрес должен быть абсолютным");
    auto start=sep+3;if(advertised.compare(start,7,"0.0.0.0")==0&&(advertised.size()==start+7||advertised[start+7]==':'||advertised[start+7]=='/'||advertised[start+7]=='?'))advertised.replace(start,7,base.host);
    return advertised;
}
}
DeviceUrl camera_related_http(const DeviceUrl& base,std::string_view advertised){
    auto url=rewrite_any(base,trim(std::string(advertised)));
    if(!url.starts_with("http://")&&!url.starts_with("https://"))throw std::invalid_argument("ONVIF: неверный адрес сервиса");
    return related_device_url(base,url);
}
std::string camera_rtsp_uri(const DeviceUrl& base,std::string_view advertised){
    auto value=trim(std::string(advertised));if(!value.starts_with("rtsp://")||value.size()>2048||value.find('#')!=std::string::npos)throw std::invalid_argument("ONVIF: неверная RTSP ссылка");
    if(std::any_of(value.begin(),value.end(),[](unsigned char c){return c<=32||c>=127||c=='\\';}))throw std::invalid_argument("ONVIF: неверная RTSP ссылка");
    auto end=value.find_first_of("/?",7);auto authority=value.substr(7,end==std::string::npos?std::string::npos:end-7);auto at=authority.rfind('@');
    if(at!=std::string::npos){if(authority.find('@')!=at)throw std::invalid_argument("ONVIF: неверная RTSP авторизация");value.erase(7,at+1);}
    value=rewrite_any(base,std::move(value));end=value.find_first_of("/?",7);authority=value.substr(7,end==std::string::npos?std::string::npos:end-7);bool explicit_port=authority.find(':')!=std::string::npos;
    auto checked=local_device_url("http://"+value.substr(7));
    if(checked.host!=base.host)throw std::invalid_argument("ONVIF: RTSP адрес другого устройства");
    return "rtsp://"+checked.host+(explicit_port?":"+std::to_string(checked.port):"")+checked.target;
}
OnvifClient::OnvifClient(DeviceUrl base,std::string user,std::string pass):base_(std::move(base)),user_(std::move(user)),password_(std::move(pass)){
    try{auto verified=local_device_url(base_.string());if(verified.host!=base_.host||verified.target!=base_.target||verified.scheme!=base_.scheme||verified.port!=base_.port||user_.size()>256||password_.size()>4096||(user_.empty()&&!password_.empty()))throw std::invalid_argument("ONVIF: проверьте адрес и учётные данные");}
    catch(...){wipe(user_);wipe(password_);throw;}
}
OnvifClient::~OnvifClient(){wipe(user_);wipe(password_);}
OnvifDevice OnvifClient::inspect(std::stop_token stop)const{
    auto deadline=Clock::now()+std::chrono::seconds(25);check(stop,deadline);OnvifDevice result;result.base=base_;result.network=route(base_);
    auto req=[&](const DeviceUrl& url,std::string_view ns,std::string_view action,std::string_view inner={}){return request(url,ns,action,inner,user_,password_,stop,deadline);};
    try{
        auto xml=req(base_,device_ns,"GetDeviceInformation");auto& r=response(xml,device_ns,"GetDeviceInformation");
        for(auto key:{"Manufacturer","Model","FirmwareVersion","SerialNumber","HardwareId"}){auto t=field(xml,r,device_ns,key);if(!t.empty())result.info.emplace(key,std::move(t));}
    }catch(const Unsupported&){}
    std::string addr;result.media_ns=media1;
    try{
        auto xml=req(base_,device_ns,"GetCapabilities","<d:Category>All</d:Category>");auto& r=response(xml,device_ns,"GetCapabilities");
        if(auto cap=xml.child(r,device_ns,"Capabilities"))if(auto m=xml.child(*cap,schema,"Media")){addr=xml.attribute(*m,"","XAddr").value_or("");if(addr.empty())addr=field(xml,*m,schema,"XAddr",2048);}
    }catch(const Unsupported&){}
    if(addr.empty()){
        auto xml=req(base_,device_ns,"GetServices","<d:IncludeCapability>false</d:IncludeCapability>");auto& r=response(xml,device_ns,"GetServices");std::string second;
        for(auto i:r.children){auto& n=xml.node(i);if(n.ns!=device_ns||n.name!="Service")continue;auto kind=field(xml,n,device_ns,"Namespace"),url=field(xml,n,device_ns,"XAddr",2048);
            if(kind==media1){if(!addr.empty()&&addr!=url)throw std::runtime_error("ONVIF: несколько Media1 адресов");addr=url;}
            else if(kind==media2){if(!second.empty()&&second!=url)throw std::runtime_error("ONVIF: несколько Media2 адресов");second=url;}
        }if(addr.empty()&&!second.empty()){addr=second;result.media_ns=media2;}
    }
    if(addr.empty())throw Unsupported{};result.media=camera_related_http(base_,addr);
    auto xml=req(result.media,result.media_ns,"GetProfiles");auto& r=response(xml,result.media_ns,"GetProfiles");std::set<std::string> seen;
    for(auto i:r.children){auto& n=xml.node(i);if(n.ns!=result.media_ns||n.name!="Profiles")continue;auto token=xml.attribute(n,"","token").value_or("");if(token.empty()||token.size()>1024||!seen.insert(token).second||result.profiles.size()>=128)throw std::runtime_error("ONVIF: неверные профили");
        auto name=field(xml,n,schema,"Name");if(name.empty())name=field(xml,n,result.media_ns,"Name");result.profiles.push_back({token,name.empty()?token:name});}
    check(stop,deadline);if(result.network!=route(base_))throw std::runtime_error("ONVIF: маршрут изменился, повторите опрос");return result;
}
std::string OnvifClient::stream_uri(const OnvifDevice& d,std::string_view token,std::stop_token stop)const{
    auto deadline=Clock::now()+std::chrono::seconds(12);check(stop,deadline);
    if(d.base.string()!=base_.string()||d.network!=route(base_)||(d.media_ns!=media1&&d.media_ns!=media2)||std::none_of(d.profiles.begin(),d.profiles.end(),[&](auto& p){return p.token==token;}))throw std::runtime_error("ONVIF: выберите профиль после нового опроса");
    auto media=camera_related_http(base_,d.media.string());auto inner=d.media_ns==media2?std::string("<d:Protocol>RTSP</d:Protocol>"):std::string("<d:StreamSetup><tt:Stream>RTP-Unicast</tt:Stream><tt:Transport><tt:Protocol>RTSP</tt:Protocol></tt:Transport></d:StreamSetup>");
    inner+="<d:ProfileToken>"+camera_xml_escape(token)+"</d:ProfileToken>";
    auto xml=request(media,d.media_ns,"GetStreamUri",inner,user_,password_,stop,deadline);auto& r=response(xml,d.media_ns,"GetStreamUri");std::string uri;
    if(auto m=xml.child(r,d.media_ns,"MediaUri"))uri=field(xml,*m,schema,"Uri",2048);else uri=field(xml,r,d.media_ns,"Uri",2048);
    if(uri.empty())throw std::runtime_error("ONVIF: камера не вернула адрес потока");
    check(stop,deadline);if(d.network!=route(base_))throw std::runtime_error("ONVIF: маршрут изменился, повторите опрос");return camera_rtsp_uri(base_,uri);
}
void OnvifClient::play(NativeCameraPlayer& player,const OnvifDevice& dev,std::string_view uri,std::function<void()> notify)const{
    if(dev.base.string()!=base_.string()||dev.network!=route(base_))throw std::runtime_error("ONVIF: маршрут изменился, повторите опрос камеры");
    auto validated=camera_rtsp_uri(base_,uri);auto parsed=rtsp::parse_uri(validated);
    player.start(std::move(parsed),user_,password_,std::move(notify));
}
}
