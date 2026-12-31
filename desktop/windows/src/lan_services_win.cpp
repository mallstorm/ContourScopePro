#include "contour/lan_services_win.hpp"
#include "contour/mdns_win.hpp"
#include "contour/ws_discovery_win.hpp"
#include <algorithm>
#include <array>
#include <tuple>
#include <set>
namespace contour {
std::vector<LanServiceDeclaration> lan_service_declarations(const MdnsDiscovery& mdns,const WsDiscovery& ws,const LanScope* scope){
    auto allowed=[&](const std::string& ip){return scope?lan_guided_target(*scope,ip):ip=="127.0.0.1";}; // null only owned loopback fixture
    using Key=std::tuple<std::string,std::string,unsigned short,LanServiceTransport>;std::set<Key> keys;
    auto add=[&](const std::string& ip,const std::string& protocol,unsigned short port,LanServiceTransport transport){if(keys.size()<1024&&allowed(ip))keys.emplace(ip,protocol,port,transport);};
    for(const auto& item:mdns.services){
        if(!item.service.port||!allowed(item.responder)||std::find(item.service.ipv4.begin(),item.service.ipv4.end(),item.responder)==item.service.ipv4.end())continue;
        // Production mdns_services already requires service_type(ptr.name),
        // including the .local suffix and exact _tcp/_udp label. Re-validate
        // at this authorization projection as defense against malformed DTOs.
        const auto key=mdns_key(item.service.type);try{if(item.service.type.size()!=3||mdns_key(mdns_type(mdns_display(item.service.type)))!=key)continue;}catch(const std::invalid_argument&){continue;}
        std::string protocol="mDNS";
        const auto transport=item.service.type.size()==3&&mdns_key({item.service.type[1]})==mdns_key({"_tcp"})?LanServiceTransport::tcp:item.service.type.size()==3&&mdns_key({item.service.type[1]})==mdns_key({"_udp"})?LanServiceTransport::udp:LanServiceTransport::unknown;
        for(const auto& pair:std::array<std::pair<const char*,const char*>,18>{{{"_http._tcp.local","HTTP"},{"_https._tcp.local","HTTPS"},{"_ssh._tcp.local","SSH"},{"_rfb._tcp.local","VNC"},{"_vnc._tcp.local","VNC"},{"_rdp._tcp.local","RDP"},{"_smb._tcp.local","SMB"},{"_rtsp._tcp.local","RTSP"},{"_telnet._tcp.local","Telnet"},{"_mqtt._tcp.local","MQTT"},{"_mqtts._tcp.local","MQTT TLS"},{"_secure-mqtt._tcp.local","MQTT TLS"},{"_ipp._tcp.local","IPP"},{"_ipps._tcp.local","IPPS"},{"_googlecast._tcp.local","Cast"},{"_airplay._tcp.local","AirPlay"},{"_raop._tcp.local","RAOP"},{"_snmp._udp.local","SNMP"}}})
            if(key==mdns_key(mdns_type(pair.first))){protocol=pair.second;break;}
        // Secure advertisement dominates a plain alias at the same exact peer/port.
        if(protocol=="MQTT TLS")keys.erase({item.responder,"MQTT",item.service.port,LanServiceTransport::tcp});
        if(protocol=="MQTT"&&keys.contains({item.responder,"MQTT TLS",item.service.port,LanServiceTransport::tcp}))continue;
        add(item.responder,protocol,item.service.port,transport);
    }
    for(const auto& item:ws.devices){if(!allowed(item.responder))continue;bool address=false;
        for(const auto& raw:item.xaddrs)try{auto url=local_device_url(raw.string());if(url.host!=item.responder||url.host!=raw.host||url.port!=raw.port||url.scheme!=raw.scheme||url.target!=raw.target)continue;address=true;add(item.responder,url.secure()?"WS-Discovery HTTPS":"WS-Discovery HTTP",url.port,LanServiceTransport::tcp);}catch(...){}
        if(!address)add(item.responder,"WS-Discovery",0,LanServiceTransport::unknown);
    }
    std::vector<LanServiceDeclaration> result;result.reserve(keys.size());for(const auto& [ip,protocol,port,transport]:keys)result.push_back({ip,protocol,port,transport});return result;
}

Report diagnose_lan_services(const LanScope& scope,const std::string& route,std::stop_token stop,Progress progress,std::vector<LanServiceDeclaration>* declarations,std::function<bool()> owner){
    Report r;r.title="Сервисы локальной сети";r.target="local://services/"+scope.source;r.route=route;r.started=utc_now();r.state=TaskState::running;r.units_total=2;
    auto fact=[&](Fact value){r.facts.push_back(value);if(progress)progress(value);};
    unsigned ok=0;std::size_t mdns_count=0,ws_count=0;MdnsDiscovery mdns;WsDiscovery ws;bool revoked=false;
    if(declarations)declarations->clear();auto current=[&]() noexcept {try{if(!revoked&&!stop.stop_requested()&&(!owner||owner()))return true;}catch(...){}revoked=true;return false;};
    fact({"LAN","observed","Только выбранный локальный интерфейс; объявления устройств не доказывают открытый порт или подлинность",0});
    try{
        mdns=discover_mdns(scope,stop,current);auto& m=mdns;mdns_count=m.services.size();++ok;
        fact({"mDNS","observed","Ответов: "+std::to_string(m.responses)+" · отклонено: "+std::to_string(m.rejected)+" · сервисов: "+std::to_string(mdns_count),0});
        for(const auto& item:m.services){
            auto desc=mdns_display(item.service.instance)+" · ответ от "+item.responder;
            if(item.service.port){desc+=" · "+mdns_display(item.service.target)+":"+std::to_string(item.service.port);for(const auto& address:item.service.ipv4)desc+=" · "+address;if(item.service.ipv4.empty())desc+=" · IPv4 в выбранной подсети не подтверждён";}
            else desc+=" · адрес/порт не подтверждены объявлением";
            fact({"mDNS","observed",std::move(desc),0});
        }
        if(!mdns_count)fact({"mDNS","observed","Нет объявлений; это не доказывает отсутствие устройств или блокировку",0});
    }catch(const std::exception& e){fact({"mDNS","error",stop.stop_requested()?"Отменено":e.what(),0});}
    ++r.units_done;
    if(current())try{
        ws=discover_ws_devices(scope,stop,current);auto& w=ws;ws_count=w.devices.size();++ok;
        fact({"WS-Discovery","observed","Ответов: "+std::to_string(w.responses)+" · отклонено: "+std::to_string(w.rejected)+" · устройств: "+std::to_string(ws_count),0});
        for(const auto& item:w.devices){
            auto desc=item.responder+" · "+item.endpoint;if(!item.types.empty())desc+=" · "+item.types;
            for(const auto& x:item.xaddrs)desc+=" · "+x.origin(); // no user tokens, paths or query in persistent report
            if(item.xaddrs.empty())desc+=" · безопасный локальный XAddr не получен";
            fact({"WS-Discovery","observed",std::move(desc),0});
        }
        if(!ws_count)fact({"WS-Discovery","observed","Нет объявлений; устройства могут не поддерживать WS-Discovery",0});
    }catch(const std::exception& e){fact({"WS-Discovery","error",stop.stop_requested()?"Отменено":e.what(),0});}
    if(current())++r.units_done;
    if(declarations&&owner&&current()&&ok==2&&scope.hardware)*declarations=lan_service_declarations(mdns,ws,&scope);
    r.finished=utc_now();r.state=!current()?TaskState::cancelled:ok?TaskState::completed:TaskState::failed;
    if(r.state!=TaskState::completed&&declarations)declarations->clear();
    r.result=revoked?"cancelled":ok==2?"local_services":ok==1?"partial":"network_error";
    if(ok==1)fact({"LAN","error","Проверка частичная: один из протоколов не завершён",0});return r;
}
}
