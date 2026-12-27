#include "contour/lan_services_win.hpp"
#include "contour/mdns_win.hpp"
#include "contour/ws_discovery_win.hpp"
namespace contour {
Report diagnose_lan_services(const LanScope& scope,const std::string& route,std::stop_token stop,Progress progress){
    Report r;r.title="Сервисы локальной сети";r.target="local://services/"+scope.source;r.route=route;r.started=utc_now();r.state=TaskState::running;r.units_total=2;
    auto fact=[&](Fact value){r.facts.push_back(value);if(progress)progress(value);};
    unsigned ok=0;std::size_t mdns_count=0,ws_count=0;
    fact({"LAN","observed","Только выбранный локальный интерфейс; объявления устройств не доказывают открытый порт или подлинность",0});
    try{
        auto m=discover_mdns(scope,stop);mdns_count=m.services.size();++ok;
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
    if(!stop.stop_requested())try{
        auto w=discover_ws_devices(scope,stop);ws_count=w.devices.size();++ok;
        fact({"WS-Discovery","observed","Ответов: "+std::to_string(w.responses)+" · отклонено: "+std::to_string(w.rejected)+" · устройств: "+std::to_string(ws_count),0});
        for(const auto& item:w.devices){
            auto desc=item.responder+" · "+item.endpoint;if(!item.types.empty())desc+=" · "+item.types;
            for(const auto& x:item.xaddrs)desc+=" · "+x.origin(); // no user tokens, paths or query in persistent report
            if(item.xaddrs.empty())desc+=" · безопасный локальный XAddr не получен";
            fact({"WS-Discovery","observed",std::move(desc),0});
        }
        if(!ws_count)fact({"WS-Discovery","observed","Нет объявлений; устройства могут не поддерживать WS-Discovery",0});
    }catch(const std::exception& e){fact({"WS-Discovery","error",stop.stop_requested()?"Отменено":e.what(),0});}
    if(!stop.stop_requested())++r.units_done;
    r.finished=utc_now();r.state=stop.stop_requested()?TaskState::cancelled:ok?TaskState::completed:TaskState::failed;
    r.result=stop.stop_requested()?"cancelled":ok==2?"local_services":ok==1?"partial":"network_error";
    if(ok==1)fact({"LAN","error","Проверка частичная: один из протоколов не завершён",0});return r;
}
}
