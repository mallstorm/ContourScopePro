#include "contour/gateway_device_win.hpp"
#include "contour/network_scope_win.hpp"
#include "contour/device_xml_win.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <curl/curl.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <map>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::string_view upnp="urn:schemas-upnp-org:device-1-0";
constexpr std::size_t body_cap=256*1024;
struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d))throw std::runtime_error("SSDP: Winsock недоступен");}~Wsa(){WSACleanup();}};
struct Udp{SOCKET s=INVALID_SOCKET;~Udp(){if(s!=INVALID_SOCKET)closesocket(s);}};
enum class PeerPolicy {gateway_only,selected_device};
struct Guard{
    const LanScope* scope;std::string gateway;std::stop_token stop;const std::function<bool()>& owner;bool revoked=false;PeerPolicy policy=PeerPolicy::gateway_only;
    std::string source()const{return scope?scope->source:"127.0.0.1";}
    bool current(bool exact=false)noexcept{
        try{
            if(revoked||stop.stop_requested()||(scope&&!owner)||(owner&&!owner()))throw std::runtime_error("owner");
            if(scope){if(exact){auto snapshot=observe_network_scope();if(!scope->hardware||!snapshot.owns_exact_scope(*scope)||snapshot.scope_digest(*scope).empty()||snapshot.route_digest.empty()||!lan_endpoint_onlink(*scope,gateway))throw std::runtime_error("scope");if(policy==PeerPolicy::gateway_only){if(!snapshot.gateway_inventory_complete||lan_gateway_address(*scope,snapshot.gateway_routes)!=gateway)throw std::runtime_error("gateway");}else if(!lan_guided_target(*scope,gateway))throw std::runtime_error("selected device");}}
            else if(gateway!="127.0.0.1")throw std::runtime_error("loopback");
            return true;
        }catch(...){revoked=true;return false;}
    }
    void require(bool exact=false){if(!current(exact))throw std::runtime_error(policy==PeerPolicy::gateway_only?"Шлюз или локальная сеть больше не подтверждены":"Локальная конечная точка или сеть больше не подтверждены");}
};
sockaddr_in ipv4(std::string_view host,unsigned short port){sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(port);std::string value(host);if(InetPtonA(AF_INET,value.c_str(),&a.sin_addr)!=1)throw std::invalid_argument("Неверный IPv4");return a;}
std::string literal(const sockaddr_in& from){char ip[INET_ADDRSTRLEN]{};return InetNtopA(AF_INET,const_cast<IN_ADDR*>(&from.sin_addr),ip,sizeof(ip))?ip:"";}
DeviceUrl checked_descriptor(const GatewayIgd& igd,const std::string& gateway){
    if(!igd_device_type(igd.type))throw std::invalid_argument("Нет объявления IGD");
    auto url=local_device_url(igd.descriptor.string());
    if(url.host!=gateway||url.host!=igd.descriptor.host||url.scheme!=igd.descriptor.scheme||url.port!=igd.descriptor.port||url.target!=igd.descriptor.target||url.target.find('?')!=std::string::npos)throw std::invalid_argument("Адрес описания IGD не относится к выбранному шлюзу");
    return url;
}
std::vector<GatewayIgd> collect_igd(Guard& owner,unsigned short fixture_port){
    owner.require(true);Wsa wsa;Udp socket;socket.s=::socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(socket.s==INVALID_SOCKET)throw std::runtime_error("SSDP: сокет недоступен");
    auto local=ipv4(owner.source(),0),target=ipv4(owner.scope?"239.255.255.250":"127.0.0.1",owner.scope?1900:fixture_port);
    if(bind(socket.s,reinterpret_cast<sockaddr*>(&local),sizeof(local)))throw std::runtime_error("SSDP: исходный адрес недоступен");
    if(owner.scope){DWORD ttl=1;if(setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_IF,reinterpret_cast<const char*>(&local.sin_addr),sizeof(local.sin_addr))||setsockopt(socket.s,IPPROTO_IP,IP_MULTICAST_TTL,reinterpret_cast<const char*>(&ttl),sizeof(ttl)))throw std::runtime_error("SSDP: не удалось выбрать интерфейс");}
    for(const auto* type:{"urn:schemas-upnp-org:device:InternetGatewayDevice:1","urn:schemas-upnp-org:device:InternetGatewayDevice:2"}){
        owner.require(true);auto q=std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: ")+type+"\r\n\r\n";
        if(sendto(socket.s,q.data(),static_cast<int>(q.size()),0,reinterpret_cast<sockaddr*>(&target),sizeof(target))!=static_cast<int>(q.size()))throw std::runtime_error("SSDP: запрос не отправлен");
    }
    auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(2800);std::map<std::string,GatewayIgd> found;unsigned received=0;
    while(std::chrono::steady_clock::now()<deadline&&received<128){
        owner.require();fd_set read{};FD_SET(socket.s,&read);timeval tv{0,100000};auto ready=select(0,&read,nullptr,nullptr,&tv);if(ready==SOCKET_ERROR)throw std::runtime_error("SSDP: ожидание недоступно");if(!ready)continue;
        std::array<char,8192> bytes{};sockaddr_in from{};int len=sizeof(from);auto got=recvfrom(socket.s,bytes.data(),static_cast<int>(bytes.size()),0,reinterpret_cast<sockaddr*>(&from),&len);++received;
        if(got<=0||from.sin_family!=AF_INET||literal(from)!=owner.gateway||(!owner.scope&&ntohs(from.sin_port)!=fixture_port))continue;
        auto ann=parse_ssdp_igd_response(std::string_view(bytes.data(),static_cast<std::size_t>(got)),owner.gateway);if(!ann)continue;
        auto key=ann->location.string();auto old=found.find(key);if(old==found.end()){if(found.size()>=16)throw std::runtime_error("SSDP: слишком много неоднозначных адресов IGD");found.emplace(std::move(key),GatewayIgd{std::move(ann->location),std::move(ann->st)});}
        else if(ann->st.ends_with(":2"))old->second.type=ann->st;
    }
    owner.require(true);std::vector<GatewayIgd> out;for(auto& [key,record]:found)out.push_back(std::move(record));return out;
}
struct Runtime{Runtime(){if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("HTTP недоступен");}~Runtime(){curl_global_cleanup();}};
struct Curl{CURL* p=nullptr;Curl(){static Runtime runtime;p=curl_easy_init();if(!p)throw std::runtime_error("HTTP недоступен");}~Curl(){curl_easy_cleanup(p);}};
template<class T>void opt(CURL* p,CURLoption key,T value){if(curl_easy_setopt(p,key,value)!=CURLE_OK)throw std::runtime_error("Не удалось установить безопасный HTTP-режим");}
struct Response{std::string body,type;unsigned status=0;long auth=0;bool overflow=false;~Response(){if(!body.empty())SecureZeroMemory(body.data(),body.size());}};
std::size_t receive(char* data,std::size_t size,std::size_t count,void* context)noexcept{
    auto& out=*static_cast<Response*>(context);if(size&&count>body_cap/size){out.overflow=true;return 0;}auto n=size*count;if(n>body_cap-out.body.size()){out.overflow=true;return 0;}try{out.body.append(data,n);return n;}catch(...){out.overflow=true;return 0;}
}
struct Prereq{Guard& owner;const DeviceUrl& url;bool accepted=false;};
int prereq(void* opaque,char* remote,char* local,int port,int)noexcept{
    auto& c=*static_cast<Prereq*>(opaque);try{c.accepted=false;if(!remote||!local||c.url.host!=remote||c.owner.source()!=local||port!=c.url.port||!c.owner.current(true))return CURL_PREREQFUNC_ABORT;c.accepted=true;return CURL_PREREQFUNC_OK;}catch(...){return CURL_PREREQFUNC_ABORT;}
}
int progress(void* opaque,curl_off_t,curl_off_t,curl_off_t,curl_off_t)noexcept{return static_cast<Guard*>(opaque)->current()?0:1;}
void transfer(Guard& owner,const DeviceUrl& url,Response& out){
    owner.require(true);if(url.host!=owner.gateway)throw std::invalid_argument(owner.policy==PeerPolicy::gateway_only?"HTTP не относится к выбранному шлюзу":"HTTP не относится к выбранному устройству");
    Curl curl;auto* p=curl.p;auto endpoint=url.string(),source=owner.source();Prereq receipt{owner,url};
    opt(p,CURLOPT_URL,endpoint.c_str());opt(p,CURLOPT_PROTOCOLS_STR,url.scheme.c_str());opt(p,CURLOPT_REDIR_PROTOCOLS_STR,url.scheme.c_str());opt(p,CURLOPT_PROXY,"");opt(p,CURLOPT_NOPROXY,"*");opt(p,CURLOPT_FOLLOWLOCATION,0L);
    opt(p,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));opt(p,CURLOPT_HTTPAUTH,static_cast<long>(CURLAUTH_NONE));opt(p,CURLOPT_UNRESTRICTED_AUTH,0L);
    opt(p,CURLOPT_INTERFACE,source.c_str());opt(p,CURLOPT_IPRESOLVE,static_cast<long>(CURL_IPRESOLVE_V4));opt(p,CURLOPT_SSL_VERIFYPEER,1L);opt(p,CURLOPT_SSL_VERIFYHOST,2L);opt(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    opt(p,CURLOPT_FRESH_CONNECT,1L);opt(p,CURLOPT_FORBID_REUSE,1L);opt(p,CURLOPT_SSL_SESSIONID_CACHE,0L);opt(p,CURLOPT_NOSIGNAL,1L);opt(p,CURLOPT_VERBOSE,0L);opt(p,CURLOPT_CONNECTTIMEOUT_MS,3000L);opt(p,CURLOPT_TIMEOUT_MS,5000L);
    opt(p,CURLOPT_PREREQFUNCTION,prereq);opt(p,CURLOPT_PREREQDATA,&receipt);opt(p,CURLOPT_XFERINFOFUNCTION,progress);opt(p,CURLOPT_XFERINFODATA,&owner);opt(p,CURLOPT_NOPROGRESS,0L);
    opt(p,CURLOPT_WRITEFUNCTION,receive);opt(p,CURLOPT_WRITEDATA,&out);opt(p,CURLOPT_MAXFILESIZE_LARGE,static_cast<curl_off_t>(body_cap));opt(p,CURLOPT_HTTPGET,1L);
    if(curl_easy_perform(p)!=CURLE_OK||out.overflow||!receipt.accepted)throw std::runtime_error(url.secure()?"Доверенный HTTPS-ответ не подтверждён":"HTTP-ответ не подтверждён");
    char *remote=nullptr,*local=nullptr,*type=nullptr;long port=0,status=0;
    if(curl_easy_getinfo(p,CURLINFO_PRIMARY_IP,&remote)!=CURLE_OK||!remote||url.host!=remote||curl_easy_getinfo(p,CURLINFO_LOCAL_IP,&local)!=CURLE_OK||!local||source!=local||curl_easy_getinfo(p,CURLINFO_PRIMARY_PORT,&port)!=CURLE_OK||port!=url.port||curl_easy_getinfo(p,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK||status<100||status>599)throw std::runtime_error("Точный HTTP-ответ не подтверждён");
    out.status=static_cast<unsigned>(status);if(curl_easy_getinfo(p,CURLINFO_CONTENT_TYPE,&type)==CURLE_OK&&type){std::string value(type);if(value.size()<=256){for(char& c:value)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');out.type=std::move(value);}}
    if(curl_easy_getinfo(p,CURLINFO_HTTPAUTH_AVAIL,&out.auth)!=CURLE_OK)out.auth=0;
    owner.require(true);
}
std::string direct_field(const DeviceXml& xml,const DeviceXmlNode& dev,std::string_view name){
    const DeviceXmlNode* found=nullptr;for(auto idx:dev.children){auto& node=xml.node(idx);if(node.ns==upnp&&node.name==name){if(found)throw std::runtime_error("IGD: неоднозначное поле");found=&node;}}
    if(!found)return {};if(!found->children.empty()||found->text.size()>256||std::any_of(found->text.begin(),found->text.end(),[](unsigned char c){return c<32||c==127;}))throw std::runtime_error("IGD: недопустимое поле");auto unicode=wide(found->text);if(std::any_of(unicode.begin(),unicode.end(),[](wchar_t c){return c>=0x7f&&c<=0x9f||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069);}))throw std::runtime_error("IGD: недопустимый управляющий символ");return trim(found->text);
}
GatewayIdentity read_igd(Guard& owner,const GatewayIgd& igd){auto url=checked_descriptor(igd,owner.gateway);Response reply;transfer(owner,url,reply);if(reply.status!=200)throw std::runtime_error("Описание IGD не получено");auto identity=gateway_parse_igd_description(reply.body,igd);owner.require(true);return identity;}
GatewayWebReceipt probe_web(Guard& owner,bool https,unsigned short port){
    auto url=local_device_url(std::string(https?"https://":"http://")+owner.gateway+":"+std::to_string(port)+"/");Response reply;transfer(owner,url,reply);
    const bool html_type=reply.type=="text/html"||reply.type.starts_with("text/html;")||reply.type=="application/xhtml+xml"||reply.type.starts_with("application/xhtml+xml;");
    // No claim of an admin panel, model or access from a generic HTTP status.
    const bool html=reply.status>=200&&reply.status<300&&!reply.body.empty()&&html_type;
    const bool login=reply.status==401&&reply.auth!=0;
    return {url.scheme,url.host,url.port,reply.status,html,login};
}
}
GatewayIdentity gateway_parse_igd_description(std::string_view xml,const GatewayIgd& igd){
    if(!igd_device_type(igd.type))throw std::invalid_argument("Нет объявления IGD");auto doc=DeviceXml::parse(xml,body_cap);const auto& root=doc.root();
    if(root.ns!=upnp||root.name!="root")throw std::runtime_error("Не описание UPnP IGD");const DeviceXmlNode* dev=nullptr;
    for(auto idx:root.children){auto& node=doc.node(idx);if(node.ns==upnp&&node.name=="device"){if(dev)throw std::runtime_error("Неоднозначное описание IGD");dev=&node;}}
    if(!dev)throw std::runtime_error("IGD не описан");
    auto type=direct_field(doc,*dev,"deviceType");if(!igd_device_type(type)||(igd.type.ends_with(":2")&&type!=igd.type))throw std::runtime_error("Описание не подтверждает объявленный IGD");
    return {type,direct_field(doc,*dev,"friendlyName"),direct_field(doc,*dev,"manufacturer"),direct_field(doc,*dev,"modelName")};
}
std::vector<GatewayIgd> gateway_discover_igd(const LanScope& scope,const std::string& gateway,std::stop_token stop,std::function<bool()> owner){Guard guard{&scope,gateway,stop,owner};return collect_igd(guard,0);}
GatewayIdentity gateway_read_igd(const LanScope& scope,const std::string& gateway,const GatewayIgd& igd,std::stop_token stop,std::function<bool()> owner){Guard guard{&scope,gateway,stop,owner};return read_igd(guard,igd);}
GatewayWebReceipt gateway_probe_web(const LanScope& scope,const std::string& gateway,bool https,std::stop_token stop,std::function<bool()> owner){Guard guard{&scope,gateway,stop,owner};return probe_web(guard,https,https?443:80);}
GatewayWebReceipt device_probe_web(const LanScope& scope,const std::string& host,unsigned short port,bool https,std::stop_token stop,std::function<bool()> owner){
    if(!port||!owner||!lan_guided_target(scope,host))throw std::invalid_argument("Выбранный локальный IPv4/порт не подтверждён");
    Guard guard{&scope,host,stop,owner,false,PeerPolicy::selected_device};return probe_web(guard,https,port);
}
std::vector<GatewayIgd> gateway_igd_loopback_fixture(unsigned short port,std::stop_token stop,std::function<bool()> owner){if(port<1024||port==1900)throw std::invalid_argument("Некорректный fixture порт");Guard guard{nullptr,"127.0.0.1",stop,owner};return collect_igd(guard,port);}
GatewayIdentity gateway_read_igd_loopback_fixture(const GatewayIgd& igd,std::stop_token stop,std::function<bool()> owner){Guard guard{nullptr,"127.0.0.1",stop,owner};return read_igd(guard,igd);}
GatewayWebReceipt gateway_web_loopback_fixture(unsigned short port,bool https,std::stop_token stop,std::function<bool()> owner){if(port<1024)throw std::invalid_argument("Некорректный fixture порт");Guard guard{nullptr,"127.0.0.1",stop,owner};return probe_web(guard,https,port);}
GatewayWebReceipt device_web_loopback_fixture(const std::string& host,unsigned short port,bool https,std::stop_token stop,std::function<bool()> owner){
    if(port<1024||host!="127.0.0.1")throw std::invalid_argument("Некорректная fixture конечная точка");
    Guard guard{nullptr,host,stop,owner,false,PeerPolicy::selected_device};return probe_web(guard,https,port);
}
}
