#include "contour/routing_cards_win.hpp"
#include "contour/protected_settings.hpp"
#include "contour/process_routes_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <cctype>
#include <unordered_set>
#include <stdexcept>
namespace contour {
namespace {
constexpr char key[]="routing-cards-dpapi-v1";
std::string mode_name(CardMode m){
    switch(m){case CardMode::blocked:return "blocked";case CardMode::direct:return "direct";case CardMode::server:return "server";case CardMode::smart_dns:return "smart-dns";case CardMode::dpi:return "dpi";case CardMode::tor:return "tor";case CardMode::i2p:return "i2p";}throw std::runtime_error("Некорректный режим карточки");
}
CardMode parse_mode(const std::string& value){
    for(auto m:{CardMode::blocked,CardMode::direct,CardMode::server,CardMode::smart_dns,CardMode::dpi,CardMode::tor,CardMode::i2p})if(mode_name(m)==value)return m;
    throw std::runtime_error("Неизвестный режим карточки");
}
bool identifier(const std::string& id){return !id.empty()&&id.size()<=80&&std::all_of(id.begin(),id.end(),[](unsigned char c){return std::isalnum(c)||c=='-'||c=='_';});}
bool profile_key(const std::string& id){return id.size()==64&&std::all_of(id.begin(),id.end(),[](unsigned char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
void validate(RoutingCard& c,bool actual_path){
    if(!identifier(c.id)||trim(c.name).empty()||c.name.size()>160||c.executables.size()>32||c.domains.size()>64||c.reserve.size()>16)throw std::invalid_argument("Некорректная карточка маршрута");
    if(c.executables.empty()&&c.domains.empty())throw std::invalid_argument("Добавьте EXE или домены");
    std::unordered_set<std::string> seen;
    for(auto& p:c.executables){p=actual_path?canonical_executable(std::filesystem::path(wide(p))):normalize_process_route_path(p);if(!seen.insert(p).second)throw std::invalid_argument("Повтор приложения в карточке");}
    seen.clear();for(auto& d:c.domains){d=normalize_card_domain(d);if(!seen.insert(d).second)throw std::invalid_argument("Повтор домена в карточке");if(actual_path){auto ns=private_domain_namespace(d);if(!ns.empty()&&c.mode!=CardMode::blocked&&!(c.mode==CardMode::tor&&ns=="onion")&&!(c.mode==CardMode::i2p&&ns=="i2p"))throw std::invalid_argument("Для частной зоны выберите соответствующий Tor или I2P");if(ns.empty()&&c.mode==CardMode::i2p)throw std::invalid_argument("I2P без outproxy не обслуживает обычные домены");}}
    if(!valid_card_rotation(c.rotation_seconds)||(c.rotation_seconds&&c.score_best)||((c.rotation_seconds||c.score_best)&&(c.mode!=CardMode::server||!c.auto_reserve||c.reserve.empty())))throw std::invalid_argument("Ротация TCP требует выбранных резервных серверов и одного режима");
    if(c.mode==CardMode::server){if(!profile_key(c.profile_id))throw std::invalid_argument("Выберите сохранённый сервер");seen.clear();seen.insert(c.profile_id);for(auto& id:c.reserve)if(!profile_key(id)||!seen.insert(id).second)throw std::invalid_argument("Некорректный резерв");}
    else if(!c.profile_id.empty()||!c.reserve.empty()||c.auto_reserve)throw std::invalid_argument("Серверные резервы применимы только к серверной карточке");
    if(c.mode==CardMode::smart_dns){if((c.dns_transport!="doh"&&c.dns_transport!="dot"&&c.dns_transport!="doq")||!identifier(c.provider_id)||(c.provider_id.starts_with("custom-dns-")&&!custom_dns_id(c.provider_id))||c.domains.empty())throw std::invalid_argument("Smart DNS требует провайдера и домены");}
    else if(!c.provider_id.empty()||c.dns_transport!="doh")throw std::invalid_argument("Провайдер DNS указан вне Smart DNS");
}
Json encode(const RoutingCard& c){return {{"id",c.id},{"name",c.name},{"executables",c.executables},{"domains",c.domains},{"mode",mode_name(c.mode)},{"profile_id",c.profile_id},{"provider_id",c.provider_id},{"dns_transport",c.dns_transport},{"reserve",c.reserve},{"enabled",c.enabled},{"auto_reserve",c.auto_reserve},{"rotation_seconds",c.rotation_seconds},{"score_best",c.score_best}};}
RoutingCard decode(const Json& j){
    RoutingCard c;c.id=j.at("id");c.name=j.at("name");c.executables=j.at("executables").get<std::vector<std::string>>();c.domains=j.at("domains").get<std::vector<std::string>>();c.mode=parse_mode(j.at("mode"));
    c.profile_id=j.value("profile_id","");c.provider_id=j.value("provider_id","");c.dns_transport=j.value("dns_transport","doh");c.reserve=j.value("reserve",std::vector<std::string>{});c.enabled=j.value("enabled",true);c.auto_reserve=j.value("auto_reserve",false);if(j.contains("rotation_seconds")){if(!j["rotation_seconds"].is_number_unsigned()||j["rotation_seconds"].get<std::uint64_t>()>21600)throw std::invalid_argument("Invalid stored rotation");c.rotation_seconds=j["rotation_seconds"].get<unsigned>();}c.score_best=j.value("score_best",false);validate(c,false);return c;
}
void persist(Store& store,const std::vector<RoutingCard>& cards){
    if(cards.size()>128)throw std::invalid_argument("Не больше 128 карточек");Json out=Json::array();for(const auto& c:cards)out.push_back(encode(c));write_protected_setting(store,key,out);
}
}
std::string new_card_id(){GUID guid{};if(FAILED(CoCreateGuid(&guid)))throw std::runtime_error("Не удалось создать идентификатор карточки");wchar_t text[40]{};StringFromGUID2(guid,text,40);auto id=utf8(std::wstring(text));return id.substr(1,id.size()-2);}
std::vector<CustomDnsProfile> load_custom_dns_profiles(const Store& store){
    return decode_custom_dns_profiles(read_protected_setting(store,"custom-dns-profiles-v1"));
}
CustomDnsProfile save_custom_dns_profile(Store& store,CustomDnsProfile profile){
    if(store.readonly())throw std::runtime_error("Хранилище недоступно");
    auto profiles=load_custom_dns_profiles(store);
    if(profile.id.empty()){auto id=new_card_id();std::transform(id.begin(),id.end(),id.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});profile.id="custom-dns-"+id;}
    profile=validate_custom_dns_profile(std::move(profile));auto it=std::find_if(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==profile.id;});
    if(it==profiles.end())profiles.push_back(profile);else{if(it->transport!=profile.transport)throw std::invalid_argument("Смена транспорта требует нового профиля");*it=profile;}
    write_protected_setting(store,"custom-dns-profiles-v1",encode_custom_dns_profiles(profiles));return profile;
}
void delete_custom_dns_profile(Store& store,const std::string& id){
    if(store.readonly()||!custom_dns_id(id))throw std::runtime_error("Недопустимое удаление DNS");
    for(const auto& card:routing_cards(store))if(card.mode==CardMode::smart_dns&&card.provider_id==id)throw std::runtime_error("DNS назначен карточке. Сначала измените карточку.");
    auto profiles=load_custom_dns_profiles(store);auto it=std::find_if(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==id;});if(it==profiles.end())throw std::runtime_error("Свой DNS не найден");profiles.erase(it);write_protected_setting(store,"custom-dns-profiles-v1",encode_custom_dns_profiles(profiles));
}
std::vector<RoutingCard> routing_cards(const Store& store){
    try{auto j=read_protected_setting(store,key);if(!j.is_array()||j.size()>128)throw std::runtime_error("schema");std::vector<RoutingCard> result;std::unordered_set<std::string> seen;for(auto& row:j){auto c=decode(row);if(!seen.insert(c.id).second)throw std::runtime_error("duplicate");result.push_back(std::move(c));}return result;}
    catch(...){throw std::runtime_error("Карточки недоступны или повреждены. Данные не изменены.");}
}
void save_routing_card(Store& store,RoutingCard card){
    if(card.id.empty())card.id=new_card_id();validate(card,card.enabled);
    if(card.enabled&&card.mode==CardMode::server){(void)load_profile_by_id(store,card.profile_id);for(auto& id:card.reserve)(void)load_profile_by_id(store,id);}
    if(card.mode==CardMode::smart_dns&&custom_dns_id(card.provider_id)){auto profiles=load_custom_dns_profiles(store);if(std::none_of(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==card.provider_id&&p.transport==card.dns_transport;}))throw std::runtime_error("Свой DNS недоступен");}
    auto cards=routing_cards(store);auto it=std::find_if(cards.begin(),cards.end(),[&](const auto& c){return c.id==card.id;});if(it==cards.end())cards.push_back(std::move(card));else *it=std::move(card);persist(store,cards);
}
void delete_routing_card(Store& store,const std::string& id){
    auto cards=routing_cards(store);auto it=std::find_if(cards.begin(),cards.end(),[&](const auto& c){return c.id==id;});if(it==cards.end())throw std::runtime_error("Карточка не найдена");
    cards.erase(it);persist(store,cards);
}
Json make_tunnel_request(const Store& store,const std::string& fallback,const std::string& default_profile_id,const std::string& dns,bool dns_via_default,unsigned short dpi_port,unsigned short tor_port,unsigned short i2p_port){
    Json request={{"schema",1},{"fallback",fallback},{"dns",dns},{"dns_via_default",dns_via_default},{"cards",Json::array()}};
    if(fallback=="server")request["fallback_profile"]=load_profile_uri_by_id(store,default_profile_id);
    for(auto card:routing_cards(store)){
        if(!card.enabled)continue;validate(card,true);
        Json row={{"mode",card.mode==CardMode::blocked?"block":mode_name(card.mode)},{"executables",card.executables},{"domains",card.domains},{"card_id",card.id}};
        switch(card.mode){
            case CardMode::server:
                row["profile"]=load_profile_uri_by_id(store,card.profile_id);
                if(card.auto_reserve&&!card.reserve.empty()){row["reserves"]=Json::array();for(const auto& id:card.reserve)row["reserves"].push_back(load_profile_uri_by_id(store,id));if(card.rotation_seconds)row["rotation_seconds"]=card.rotation_seconds;if(card.score_best)row["score_best"]=true;}break;
            case CardMode::smart_dns:{row["provider"]=card.provider_id;row["dns_transport"]=card.dns_transport;
                if(custom_dns_id(card.provider_id)){auto profiles=load_custom_dns_profiles(store);auto found=std::find_if(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==card.provider_id&&p.transport==card.dns_transport;});if(found==profiles.end())throw std::runtime_error("Свой DNS недоступен. Измените карточку.");row["dns_endpoint"]=found->endpoint;}break;}
            case CardMode::dpi:if(!dpi_port)throw std::runtime_error("Сначала включите локальный шлюз DPI");row["port"]=dpi_port;break;
            case CardMode::tor:if(!tor_port)throw std::runtime_error("Tor ещё не подключён к сети");row["port"]=tor_port;break;
            case CardMode::i2p:if(!i2p_port)throw std::runtime_error("I2P ещё не подтвердил локальный шлюз");row["port"]=i2p_port;break;
            default:break;
        }
        request["cards"].push_back(std::move(row));
    }
    if(request["cards"].empty())throw std::runtime_error("Включите хотя бы одну карточку маршрутизации");
    return request;
}
TunnelOptions compile_routing_cards(const Store& store,TunnelOptions base,const Json& dns_registry){
    for(auto c:routing_cards(store)){
        if(!c.enabled)continue;validate(c,true);std::optional<GatewayProfile> exit;std::vector<GatewayProfile> reserves;
        switch(c.mode){
            case CardMode::blocked:break;
            case CardMode::direct:exit=GatewayProfile::parse("direct");break;
            case CardMode::server:
                exit=load_profile_by_id(store,c.profile_id);if(c.auto_reserve)for(const auto& id:c.reserve)reserves.push_back(load_profile_by_id(store,id));break;
            case CardMode::smart_dns:{
                std::string endpoint;
                for(const auto& p:dns_registry.at("providers"))if(p.value("id","")==c.provider_id){endpoint=p.at("protocols").value(c.dns_transport,"");break;}
                if(custom_dns_id(c.provider_id)){auto profiles=load_custom_dns_profiles(store);auto found=std::find_if(profiles.begin(),profiles.end(),[&](const auto& p){return p.id==c.provider_id&&p.transport==c.dns_transport;});if(found==profiles.end()||(!endpoint.empty()&&endpoint!=found->endpoint))throw std::runtime_error("Свой DNS недоступен или изменился");endpoint=found->endpoint;}
                if(endpoint.empty())throw std::runtime_error("Smart DNS провайдер недоступен");
                base.smart_dns.push_back({c.provider_id,endpoint,c.domains,c.dns_transport});exit=GatewayProfile::parse("direct");break;
            }
            default:throw std::runtime_error("Запрошенный локальный движок ещё не подключён. Маршрут не изменён.");
        }
        if(c.executables.empty())base.cards.push_back({"",exit,c.domains,false,reserves,{},c.rotation_seconds,c.score_best,c.id});
        else for(const auto& exe:c.executables)base.cards.push_back({exe,exit,c.domains,false,reserves,{},c.rotation_seconds,c.score_best,c.id});
    }
    // Validate all cross-card conflicts and fail-closed defaults before any system change.
    validate_tunnel_options(base);return base;
}
}
