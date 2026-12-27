#include "contour/dlna_win.hpp"
#include "contour/device_xml_win.hpp"
#include "contour/device_http_win.hpp"
#include "contour/platform.hpp"
#include "contour/lan_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::string_view upnp="urn:schemas-upnp-org:device-1-0",soap="http://schemas.xmlsoap.org/soap/envelope/",didl="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/",dc="http://purl.org/dc/elements/1.1/";
std::string field(const DeviceXml& xml,const DeviceXmlNode& p,std::string_view ns,std::string_view name,std::size_t limit=1024,bool schema=false){
    auto c=schema?xml.child_schema(p,ns,name):xml.child(p,ns,name);if(!c)return {};
    if(!c->children.empty()||c->text.size()>limit)throw std::runtime_error("DLNA: поле XML некорректно");return trim(c->text);
}
unsigned num(std::string_view v,unsigned cap){unsigned n=0;auto [end,ec]=std::from_chars(v.data(),v.data()+v.size(),n);if(v.empty()||ec!=std::errc{}||end!=v.data()+v.size()||n>cap)throw std::runtime_error("DLNA: неверное число результатов");return n;}
void require_http(const DeviceHttpReply& r){if(r.status<200||r.status>=300)throw std::runtime_error("DLNA: HTTP "+std::to_string(r.status));}
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Socket{SOCKET s=INVALID_SOCKET;~Socket(){if(s!=INVALID_SOCKET)closesocket(s);}};
std::vector<SsdpAnnouncement> ssdp(std::string source,const char* target,unsigned short port,const std::optional<LanScope>& scope,std::stop_token stop){
    if(stop.stop_requested())throw std::runtime_error("Отменено");
    Wsa wsa;Socket sock;sock.s=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(sock.s==INVALID_SOCKET)throw std::runtime_error("SSDP: сокет недоступен");
    sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.S_un.S_addr=htonl(Subnet4::ip(source));
    if(bind(sock.s,reinterpret_cast<sockaddr*>(&local),sizeof(local))!=0)throw std::runtime_error("SSDP: не удалось выбрать интерфейс");
    if(scope){in_addr iface=local.sin_addr;DWORD ttl=1;if(setsockopt(sock.s,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&iface),sizeof(iface))||setsockopt(sock.s,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)))throw std::runtime_error("SSDP: multicast недоступен");}
    sockaddr_in remote{};remote.sin_family=AF_INET;remote.sin_port=htons(port);if(InetPtonA(AF_INET,target,&remote.sin_addr)!=1)throw std::runtime_error("SSDP: адрес недоступен");
    constexpr std::string_view query="M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: urn:schemas-upnp-org:service:ContentDirectory:1\r\n\r\n";
    if(sendto(sock.s,query.data(),static_cast<int>(query.size()),0,reinterpret_cast<sockaddr*>(&remote),sizeof(remote))!=static_cast<int>(query.size()))throw std::runtime_error("SSDP: запрос не отправлен");
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2800);std::vector<SsdpAnnouncement> found;std::set<std::string> seen;
    while(std::chrono::steady_clock::now()<deadline&&found.size()<64){
        if(stop.stop_requested())throw std::runtime_error("Отменено");fd_set read{};FD_SET(sock.s,&read);timeval tv{0,100000};auto ready=select(0,&read,nullptr,nullptr,&tv);if(ready==SOCKET_ERROR)throw std::runtime_error("SSDP: ошибка ожидания");if(!ready)continue;
        std::array<char,8192> b{};sockaddr_in from{};int len=sizeof(from);auto got=recvfrom(sock.s,b.data(),static_cast<int>(b.size()),0,reinterpret_cast<sockaddr*>(&from),&len);if(got<=0)continue;
        auto ip=Subnet4::text(ntohl(from.sin_addr.S_un.S_addr));if(scope?!lan_scope_contains(*scope,ip):ip!="127.0.0.1")continue;
        if(auto a=parse_ssdp_response(std::string_view(b.data(),got),ip);a&&seen.insert(a->location.string()).second)found.push_back(std::move(*a));
    }return found;
}
}
DlnaDevice dlna_parse_description(const DeviceUrl& location,std::string_view data){
    auto x=DeviceXml::parse(data);auto& root=x.root();if(root.ns!=upnp||root.name!="root")throw std::runtime_error("DLNA: ожидалось описание UPnP");
    auto body=x.child(root,upnp,"device");if(!body)throw std::runtime_error("DLNA: устройство не описано");
    auto base=location;if(auto url=field(x,root,upnp,"URLBase",2048);!url.empty())base=related_device_url(location,url);
    std::vector<const DeviceXmlNode*> devices{body};
    for(std::size_t i=0;i<devices.size();++i){
        auto dev=devices[i];if(auto list=x.child(*dev,upnp,"deviceList"))for(auto idx:list->children){auto& node=x.node(idx);if(node.ns==upnp&&node.name=="device"){if(devices.size()>=32)throw std::runtime_error("DLNA: слишком много устройств");devices.push_back(&node);}}
        if(auto services=x.child(*dev,upnp,"serviceList"))for(auto idx:services->children){auto& node=x.node(idx);if(node.ns!=upnp||node.name!="service")continue;
            auto type=field(x,node,upnp,"serviceType");if(!content_directory_service(type))continue;
            auto control=field(x,node,upnp,"controlURL",2048);if(control.empty())throw std::runtime_error("DLNA: отсутствует адрес ContentDirectory");
            DlnaDevice result{location,related_device_url(base,control),field(x,*dev,upnp,"friendlyName"),field(x,*dev,upnp,"manufacturer"),field(x,*dev,upnp,"modelName"),type};
            if(result.name.empty())result.name="Медиасервер "+location.host;return result;
        }
    }
    throw std::runtime_error("UPnP устройство не объявило ContentDirectory (DLNA)");
}
DlnaPage dlna_parse_browse(const DlnaDevice& device,std::string_view data,unsigned start,unsigned requested){
    if(!requested||requested>100||start>100000||!content_directory_service(device.service))throw std::invalid_argument("DLNA: неверная страница");
    auto x=DeviceXml::parse(data);const auto& root=x.root();if(root.ns!=soap||root.name!="Envelope")throw std::runtime_error("DLNA: неверный SOAP Envelope");
    auto body=x.child(root,soap,"Body");if(!body||x.child(*body,soap,"Fault"))throw std::runtime_error("DLNA: SOAP Fault или отсутствует Body");
    auto response=x.child(*body,device.service,"BrowseResponse");if(!response)throw std::runtime_error("DLNA: неверная операция SOAP");
    DlnaPage result;result.start=start;result.number_returned=num(field(x,*response,device.service,"NumberReturned",20,true),requested);
    result.total_matches=num(field(x,*response,device.service,"TotalMatches",20,true),100000000);
    if(result.total_matches&&start+result.number_returned>result.total_matches)throw std::runtime_error("DLNA: противоречивое число результатов");
    auto list_xml=field(x,*response,device.service,"Result",1024*1024,true);
    if(list_xml.empty()){if(result.number_returned)throw std::runtime_error("DLNA: отсутствует DIDL");return result;}
    auto list=DeviceXml::parse(list_xml,1024*1024);auto& tree=list.root();if(tree.ns!=didl||tree.name!="DIDL-Lite")throw std::runtime_error("DLNA: неверный DIDL-Lite");
    std::set<std::string> ids;
    for(auto index:tree.children){
        auto& node=list.node(index);if(node.ns!=didl||(node.name!="container"&&node.name!="item"))continue;
        auto id=list.attribute(node,"","id");if(!id||id->empty()||id->size()>1024||!ids.insert(*id).second)throw std::runtime_error("DLNA: неверный или дублированный ID");
        if(result.items.size()>=requested)throw std::runtime_error("DLNA: сервер превысил число объектов");
        auto title=field(list,node,dc,"title");DlnaItem item{*id,title.empty()?*id:title,{},node.name=="container",{}};
        if(!item.container)for(auto ri:node.children){auto& res=list.node(ri);if(res.ns!=didl||res.name!="res"||!res.children.empty()||res.text.size()>2048)continue;
            auto info=list.attribute(res,"","protocolInfo").value_or("");if(!info.starts_with("http-get:"))continue;
            auto a=info.find(':',9);if(a==std::string::npos)continue;auto b=info.find(':',a+1);if(b==std::string::npos)continue;
            auto mime=info.substr(a+1,b-a-1);if(!mime.starts_with("video/")&&!mime.starts_with("audio/"))continue;
            try{auto url=related_device_url(device.control,trim(res.text));item.media=std::move(url);item.mime=mime;break;}catch(const std::exception&){}
        }
        result.items.push_back(std::move(item));
    }
    if(result.items.size()!=result.number_returned)throw std::runtime_error("DLNA: число объектов не совпало с NumberReturned");
    result.has_more=result.number_returned>0&&start+result.number_returned<=100000&&(result.total_matches?start+result.number_returned<result.total_matches:true);return result;
}
DlnaDevice dlna_describe(const DeviceUrl& u,std::stop_token stop){auto r=device_http(u,"GET",{},{},stop);require_http(r);return dlna_parse_description(u,r.body);}
DlnaPage dlna_browse(const DlnaDevice& d,std::string_view id,unsigned start,std::stop_token stop){
    if(d.control.host!=d.description.host||(d.description.secure()&&!d.control.secure()))throw std::invalid_argument("DLNA: control URL не относится к устройству");
    constexpr unsigned count=50;auto request=dlna_browse_xml(d.service,id,start,count);auto r=device_http(d.control,"POST",d.service+"#Browse",request,stop);require_http(r);return dlna_parse_browse(d,r.body,start,count);
}
std::vector<SsdpAnnouncement> discover_dlna(const LanScope& scope,std::stop_token stop){
    bool live=false;for(auto& s:local_lan_scopes())if(s.source==scope.source&&s.interface_index==scope.interface_index&&s.prefix==scope.prefix){live=true;break;}if(!live)throw std::runtime_error("Выбранный интерфейс больше недоступен");
    (void)lan_scan_subnet(scope);return ssdp(scope.source,"239.255.255.250",1900,scope,stop);
}
std::vector<SsdpAnnouncement> ssdp_loopback_fixture(unsigned short port,std::stop_token stop){if(!port)throw std::invalid_argument("SSDP fixture port");return ssdp("127.0.0.1","127.0.0.1",port,{},stop);}
}
