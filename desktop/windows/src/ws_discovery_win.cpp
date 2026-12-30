#include "contour/ws_discovery_win.hpp"
#include "contour/device_xml_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <set>
#include <stdexcept>
namespace contour {
namespace{
constexpr std::string_view soap="http://www.w3.org/2003/05/soap-envelope";
constexpr std::string_view old_addr="http://schemas.xmlsoap.org/ws/2004/08/addressing",new_addr="http://www.w3.org/2005/08/addressing";
constexpr std::string_view old_disc="http://schemas.xmlsoap.org/ws/2005/04/discovery",new_disc="http://docs.oasis-open.org/ws-dd/ns/discovery/2009/01";
std::string_view addr(bool modern){return modern?new_addr:old_addr;}
std::string_view disc(bool modern){return modern?new_disc:old_disc;}
std::string clean(std::string_view value,std::size_t limit){
    if(value.size()>limit)throw std::invalid_argument("WS-Discovery: длинное поле");
    while(!value.empty()&&(value.front()==' '||value.front()=='\r'||value.front()=='\n'||value.front()=='\t'))value.remove_prefix(1);
    while(!value.empty()&&(value.back()==' '||value.back()=='\r'||value.back()=='\n'||value.back()=='\t'))value.remove_suffix(1);
    for(unsigned char c:value)if(c<32&&c!='\t'&&c!='\n'&&c!='\r')throw std::invalid_argument("WS-Discovery: управляющие символы");
    return std::string(value);
}
bool uuid(std::string_view text){if(text.size()!=45||!text.starts_with("urn:uuid:"))return false;text.remove_prefix(9);
    for(std::size_t i=0;i<text.size();++i){auto c=text[i];if(i==8||i==13||i==18||i==23){if(c!='-')return false;}else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;}return true;}
std::string make_uuid(){GUID g{};if(FAILED(CoCreateGuid(&g)))throw std::runtime_error("WS-Discovery: идентификатор не создан");wchar_t raw[40]{};if(StringFromGUID2(g,raw,40)!=39)throw std::runtime_error("WS-Discovery: UUID");std::string result="urn:uuid:";for(int i=1;i<37;i++){auto c=raw[i];result+=static_cast<char>(c>='A'&&c<='F'?c+32:c);}if(!uuid(result))throw std::runtime_error("WS-Discovery: UUID");return result;}
std::vector<std::string> tokens(std::string_view s,unsigned max){
    std::vector<std::string> out;while(!s.empty()){auto start=s.find_first_not_of(" \r\n\t");if(start==std::string_view::npos)break;s.remove_prefix(start);auto end=s.find_first_of(" \r\n\t");if(out.size()>=max)throw std::invalid_argument("WS-Discovery: слишком много полей");out.emplace_back(s.substr(0,end));if(end==std::string_view::npos)break;s.remove_prefix(end+1);}return out;
}
const DeviceXmlNode& one(const DeviceXml& d,const DeviceXmlNode& p,std::string_view ns,std::string_view n){auto child=d.child(p,ns,n);if(!child)throw std::invalid_argument("WS-Discovery: отсутствует обязательное поле");return *child;}
using Clock=std::chrono::steady_clock;
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("WS-Discovery: Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Udp{SOCKET s=INVALID_SOCKET;~Udp(){if(s!=INVALID_SOCKET)closesocket(s);}};
std::string ip_text(const sockaddr_in& a){char ip[INET_ADDRSTRLEN]{};if(!InetNtopA(AF_INET,const_cast<IN_ADDR*>(&a.sin_addr),ip,sizeof(ip)))return{};return ip;}
sockaddr_in ipv4(std::string_view host,unsigned short port){
    sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(port);std::string copy(host);
    if(InetPtonA(AF_INET,copy.c_str(),&a.sin_addr)!=1||ip_text(a)!=copy)throw std::invalid_argument("WS-Discovery: неверный IPv4");return a;
}
bool same_scope(const LanScope& s){for(const auto& current:local_lan_scopes())if(current.source==s.source&&current.prefix==s.prefix&&current.interface_index==s.interface_index&&!s.guid.empty()&&current.guid==s.guid)return true;return false;}
}
std::string ws_probe(std::string_view id,bool modern){
    if(!uuid(id))throw std::invalid_argument("WS-Discovery: неверный MessageID");
    std::string a(addr(modern)),d(disc(modern));std::string to=modern?"urn:docs-oasis-open-org:ws-dd:ns:discovery:2009:01":"urn:schemas-xmlsoap-org:ws:2005:04:discovery";
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?><s:Envelope xmlns:s=\""+std::string(soap)+"\" xmlns:a=\""+a+"\" xmlns:d=\""+d+"\"><s:Header><a:Action>"+d+"/Probe</a:Action><a:MessageID>"+std::string(id)+"</a:MessageID><a:To>"+to+"</a:To></s:Header><s:Body><d:Probe/></s:Body></s:Envelope>";
}
std::vector<WsAnnouncement> ws_probe_matches(std::string_view xml,std::string_view sender,std::string_view id,bool modern){
    if(!local_device_ipv4(sender)||!uuid(id))throw std::invalid_argument("WS-Discovery: неверный отправитель/идентификатор");
    auto d=DeviceXml::parse(xml,32768);auto& root=d.root();if(root.ns!=soap||root.name!="Envelope")throw std::invalid_argument("WS-Discovery: не SOAP 1.2");
    auto a=addr(modern),n=disc(modern);auto& header=one(d,root,soap,"Header");
    if(clean(one(d,header,a,"RelatesTo").text,256)!=id||clean(one(d,header,a,"Action").text,512)!=std::string(n)+"/ProbeMatches")throw std::invalid_argument("WS-Discovery: ответ на другой запрос");
    auto& body=one(d,root,soap,"Body");auto& matches=one(d,body,n,"ProbeMatches");
    std::vector<WsAnnouncement> out;unsigned count=0;
    for(auto index:matches.children){const auto& m=d.node(index);if(m.ns!=n||m.name!="ProbeMatch")continue;if(++count>32)throw std::invalid_argument("WS-Discovery: слишком много устройств");
        auto& endpoint=one(d,m,a,"EndpointReference");auto address=clean(one(d,endpoint,a,"Address").text,256);if(!uuid(address))continue;
        WsAnnouncement item;item.responder=sender;item.endpoint=address;
        if(auto types=d.child(m,n,"Types")){auto raw=clean(types->text,1024);for(auto& t:tokens(raw,16)){
            // QNames are advertised text, not independently verified device types.
            if(t.size()>128||std::any_of(t.begin(),t.end(),[](unsigned char c){return !(c==':'||c=='_'||c=='-'||c=='.'||(c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z'));}))continue;
            if(!item.types.empty())item.types+=' ';item.types+=t;
        }}
        if(auto xs=d.child(m,n,"XAddrs"))for(const auto& raw:tokens(clean(xs->text,4096),8))try{
            auto url=local_device_url(raw);if(url.host!=sender)continue;
            if(std::none_of(item.xaddrs.begin(),item.xaddrs.end(),[&](const auto& v){return v.string()==url.string();}))item.xaddrs.push_back(std::move(url));
        }catch(const std::invalid_argument&){}
        out.push_back(std::move(item));
    }return out;
}
namespace {
WsDiscovery collect(const LanScope& scope,unsigned short port,bool fixture,std::stop_token stop,const std::function<bool()>& owner){
    auto check_owner=[&]{if(stop.stop_requested()||(owner&&!owner()))throw std::runtime_error("WS-Discovery: отменено или локальный контекст отозван");};check_owner();
    if(!fixture){if(!same_scope(scope))throw std::runtime_error("WS-Discovery: интерфейс изменился");lan_scan_subnet(scope);}
    Wsa wsa;Udp socket;socket.s=::socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(socket.s==INVALID_SOCKET)throw std::runtime_error("WS-Discovery: UDP недоступен");
    auto local=ipv4(fixture?"127.0.0.1":scope.source,0),target=ipv4(fixture?"127.0.0.1":"239.255.255.250",port);
    if(bind(socket.s,reinterpret_cast<sockaddr*>(&local),sizeof(local))==SOCKET_ERROR)throw std::runtime_error("WS-Discovery: не удалось привязать интерфейс");
    if(!fixture){DWORD ttl=1;if(setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&local.sin_addr),sizeof(local.sin_addr))||setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)))throw std::runtime_error("WS-Discovery: multicast недоступен на интерфейсе");}
    u_long nonblocking=1;if(ioctlsocket(socket.s,FIONBIO,&nonblocking))throw std::runtime_error("WS-Discovery: режим сокета недоступен");
    auto old_id=make_uuid(),new_id=make_uuid();for(bool modern:{false,true}){check_owner();auto q=ws_probe(modern?new_id:old_id,modern);if(sendto(socket.s,q.data(),static_cast<int>(q.size()),0,reinterpret_cast<const sockaddr*>(&target),sizeof(target))!=static_cast<int>(q.size()))throw std::runtime_error("WS-Discovery: Probe не отправлен");}
    WsDiscovery result;std::set<std::string> seen;std::array<char,32768> buf{};auto deadline=Clock::now()+std::chrono::seconds(4);
    while(Clock::now()<deadline&&result.responses+result.rejected<256){
        check_owner();
        WSAPOLLFD poll{socket.s,POLLRDNORM,0};int ready=WSAPoll(&poll,1,100);if(ready==SOCKET_ERROR)throw std::runtime_error("WS-Discovery: ошибка ожидания UDP");if(!ready)continue;if(!(poll.revents&POLLRDNORM))throw std::runtime_error("WS-Discovery: UDP сокет закрыт");
        sockaddr_in from{};int from_len=sizeof(from);int n=recvfrom(socket.s,buf.data(),static_cast<int>(buf.size()),0,reinterpret_cast<sockaddr*>(&from),&from_len);
        if(n==SOCKET_ERROR){if(WSAGetLastError()==WSAEWOULDBLOCK)continue;++result.rejected;continue;}
        auto ip=ip_text(from);if(n<=0||from.sin_family!=AF_INET||(fixture?(ip!="127.0.0.1"||ntohs(from.sin_port)!=port):!lan_scope_contains(scope,ip))){++result.rejected;continue;}
        std::vector<WsAnnouncement> matches;bool accepted=false;
        for(bool modern:{false,true})try{matches=ws_probe_matches(std::string_view(buf.data(),n),ip,modern?new_id:old_id,modern);accepted=true;break;}catch(const std::exception&){}
        if(!accepted){++result.rejected;continue;}++result.responses;
        for(auto& device:matches){auto key=device.responder+"|"+device.endpoint;if(result.devices.size()>=128)break;if(seen.insert(key).second)result.devices.push_back(std::move(device));}
    }
    check_owner();if(!fixture&&!same_scope(scope))throw std::runtime_error("WS-Discovery: сеть изменилась во время проверки");return result;
}
}
WsDiscovery discover_ws_devices(const LanScope& scope,std::stop_token stop,std::function<bool()> owner){return collect(scope,3702,false,stop,owner);}
WsDiscovery ws_loopback_fixture(unsigned short port,std::stop_token stop,std::function<bool()> owner){if(port<1024||port==3702)throw std::invalid_argument("WS-Discovery: неверный fixture порт");return collect({},port,true,stop,owner);}
}
