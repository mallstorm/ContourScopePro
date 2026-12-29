#include "contour/router.hpp"
#include "contour/dav_path.hpp"
#include <algorithm>
#include <array>
#include <iterator>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::size_t max_body=1024*1024,max_rows=512,max_field=512;
struct Error:std::runtime_error{int status,rpc;Error(const char* message,int http=0,int ubus=0):std::runtime_error(message),status(http),rpc(ubus){}};
void check(std::stop_token stop){if(stop.stop_requested())throw Error("Опрос отменён");}
void wipe(std::string& s) noexcept{volatile char* p=s.empty()?nullptr:s.data();for(std::size_t i=0;i<s.size();++i)p[i]=0;s.clear();}
struct Wipe{std::string& text;~Wipe(){wipe(text);}};
bool has_control(std::string_view s){return std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});}
void require_object(const Json& j){if(!j.is_object())throw Error("Некорректный объект API");}
const Json& require_array(const Json& j,const char* field){if(!j.is_object()||!j.contains(field)||!j[field].is_array())throw Error("Некорректный список API");return j[field];}
Json singleton(Json j){if(j.is_object())return j;if(j.is_array()&&j.size()==1&&j[0].is_object())return std::move(j[0]);throw Error("Неоднозначный ответ API роутера");}
Json safe_json(std::string_view raw){
 if(raw.empty()||raw.size()>max_body)throw Error("Размер ответа API вне допустимого диапазона");
 bool in_string=false,escape=false;unsigned depth=0;
 for(char c:raw){if(in_string){if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')in_string=false;continue;}
    if(c=='"')in_string=true;else if(c=='{'||c=='['){if(++depth>24)throw Error("Вложенность ответа API превышает предел");}else if(c=='}'||c==']'){if(!depth)throw Error("Некорректный JSON API");--depth;}}
 if(in_string||depth)throw Error("Некорректный JSON API");
 auto j=Json::parse(raw,nullptr,false);if(j.is_discarded()||(!j.is_object()&&!j.is_array()))throw Error("Некорректный JSON API");return j;
}
bool token_ok(std::string_view s){return s.size()==32&&std::all_of(s.begin(),s.end(),[](unsigned char c){return(c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');})&&s!="00000000000000000000000000000000";}
bool unavailable(const Error& e){return e.status==403||e.status==404||e.status==405||e.status==501||(e.status==-1&&(e.rpc==3||e.rpc==4||e.rpc==6||e.rpc==-32002));}
class Reader {
 RouterHttp http_;std::stop_token stop_;std::string token_,basic_;const std::string& user_;const std::string& secret_;RouterObservation result_;
 std::string safe(std::string s){
    for(auto key:{std::string_view(secret_),std::string_view(user_),std::string_view(token_),std::string_view(basic_)}){
        if(key.empty())continue;std::size_t at=0;while((at=s.find(key,at))!=std::string::npos){s.replace(at,key.size(),"[скрыто]");at+=std::string_view("[скрыто]").size();if(s.size()>8192)return "[данные скрыты]";}}
    for(auto& c:s)if(static_cast<unsigned char>(c)<32||c==127)c=' ';
    if(s.size()>max_field){auto n=max_field;while(n&& (static_cast<unsigned char>(s[n])&0xc0)==0x80)--n;s.resize(n);s+="…";}return s;
 }
 std::string val(const Json& obj,const char* key){
    require_object(obj);if(!obj.contains(key)||obj[key].is_null())return {};
    const auto& v=obj[key];if(v.is_string())return safe(v.get<std::string>());if(v.is_boolean())return v.get<bool>()?"да":"нет";if(v.is_number())return safe(v.dump());throw Error("Некорректное поле API");
 }
 void append(std::string group,std::initializer_list<std::pair<std::string,std::string>> fields,std::size_t& total){
    check(stop_);++total;if(result_.facts.size()>=max_rows){result_.partial=true;return;}std::string detail;
    for(auto& [key,value]:fields)if(!value.empty()){if(!detail.empty())detail+=" · ";detail+=key+": "+value;}
    if(detail.empty())detail="Нет полей в ответе";result_.facts.push_back({std::move(group),"observed",std::move(detail),0});
 }
 void warning(std::string label){result_.partial=true;if(result_.facts.size()<max_rows+8)result_.facts.push_back({std::move(label),"warning","Раздел не подтверждён: API недоступен или недостаточно прав",0});}
 template<class F>void optional(std::string name,F fn){try{fn();}catch(const Error& e){check(stop_);if(!unavailable(e))throw;warning(std::move(name));}}
 Json request(const std::string& path,bool auth,std::string body={}){
    Wipe clear_body{body};check(stop_);auto r=http_(path,auth,body,stop_);Wipe clear_reply{r.body};check(stop_);
    if(r.status<200||r.status>=300){if(r.status==401)throw Error("API отклонил авторизацию",401);if(r.status>=300&&r.status<400)throw Error("Редирект API запрещён",r.status);throw Error("API отклонил запрос",r.status);}
    return safe_json(r.body);
 }
 Json rpc(const char* object,const char* method,Json args=Json::object()){
    auto session=token_.empty()?std::string(32,'0'):token_;Wipe clear_session{session};
    auto payload=Json{{"jsonrpc","2.0"},{"id",1},{"method","call"},{"params",Json::array({session,object,method,std::move(args)})}}.dump();
    auto r=request("/ubus",false,std::move(payload));require_object(r);
    if(r.value("jsonrpc",std::string{})!="2.0"||!r.contains("id")||r["id"]!=1)throw Error("Неверный идентификатор ответа ubus");
    if(r.contains("error")){auto& e=r["error"];if(!e.is_object()||!e.contains("code")||!e["code"].is_number_integer())throw Error("Некорректная ошибка ubus");throw Error("API ubus отклонил запрос",-1,e["code"].get<int>());}
    auto& v=require_array(r,"result");if(v.empty()||!v[0].is_number_integer())throw Error("Некорректный ответ ubus");auto code=v[0].get<int>();if(code!=0)throw Error("API ubus отклонил операцию",-1,code);
    if(v.size()==1)return Json::object();if(v.size()!=2||!v[1].is_object())throw Error("Некорректный результат ubus");return v[1];
 }
 void routeros(){
    auto id=singleton(request("/rest/system/identity",true));auto name=val(id,"name");if(name.empty())throw Error("RouterOS: имя системы не подтверждено");
    append("Система",{{"Имя",name},{"Производитель","MikroTik"}},result_.systems);
    optional("Ресурсы",[&]{auto o=singleton(request("/rest/system/resource",true));append("Система",{{"Модель",val(o,"board-name")},{"Версия",val(o,"version")},{"Uptime",val(o,"uptime")}},result_.systems);});
    optional("Интерфейсы",[&]{auto rows=request("/rest/interface",true);if(!rows.is_array())throw Error("Некорректный список интерфейсов");
      for(const auto& o:rows)append("Интерфейс",{{"Имя",val(o,"name")},{"Тип",val(o,"type")},{"Работает",val(o,"running")}},result_.interfaces);});
    optional("DHCP",[&]{auto rows=request("/rest/ip/dhcp-server/lease",true);if(!rows.is_array())throw Error("Некорректный список DHCP");
      for(const auto& o:rows)append("DHCP",{{"Узел",val(o,"host-name")},{"IP",val(o,"address")},{"MAC",val(o,"mac-address")},{"Статус",val(o,"status")}},result_.leases);});
 }
 std::string addresses(const Json& row){std::string out;for(const auto* family:{"ipv4-address","ipv6-address"})if(row.contains(family)){
    for(const auto& a:require_array(row,family)){auto s=val(a,"address");if(!s.empty()){if(!out.empty())out+=", ";out+=s;if(out.size()>max_field)return safe(out);}}}return out;}
 void lease(const Json& row,const char* source,const char* ip_field){append("DHCP",{{"Узел",val(row,"hostname")},{"IP",val(row,ip_field)},{"MAC",val(row,"mac")},{"Источник",source}},result_.leases);}
 void dhcp(){
   try{auto response=rpc("luci-rpc","getDHCPLeases",Json{{"family",4}});for(const auto& row:require_array(response,"dhcp_leases"))lease(row,"LuCI","ipaddr");return;}
   catch(const Error& e){check(stop_);if(!unavailable(e))throw;}
   try{auto response=rpc("dhcp","ipv4leases");if(!response.contains("device")||!response["device"].is_object())throw Error("Некорректный ответ DHCP odhcpd");
       for(const auto& device:response["device"])for(const auto& row:require_array(device,"leases"))lease(row,"odhcpd",row.contains("address")?"address":"ipaddr");
   }catch(const Error& e){check(stop_);if(!unavailable(e))throw;warning("DHCP LuCI/odhcpd");}
 }
 void logout() noexcept{if(token_.empty())return;try{if(!stop_.stop_requested())rpc("session","destroy",Json{{"ubus_rpc_session",token_}});else warning("Сессия истечёт через 60 с");}catch(...){try{warning("Сессия истечёт через 60 с");}catch(...){}}}
 void openwrt(){
    auto login=rpc("session","login",Json{{"username",user_},{"password",secret_},{"timeout",60}});
    if(!login.contains("ubus_rpc_session")||!login["ubus_rpc_session"].is_string())throw Error("OpenWrt: вход не подтверждён",401);
    token_=login["ubus_rpc_session"].get<std::string>();if(!token_ok(token_)){wipe(token_);throw Error("OpenWrt: недействительная сессия",401);}
    try{
       auto b=rpc("system","board");auto name=val(b,"hostname");if(name.empty())throw Error("OpenWrt: имя системы не подтверждено");
       std::string release;if(b.contains("release")&&b["release"].is_object())release=val(b["release"],"distribution")+" "+val(b["release"],"version");
       append("Система",{{"Имя",name},{"Модель",val(b,"model")},{"Платформа",val(b,"system")},{"Версия",release}},result_.systems);
       optional("Состояние",[&]{auto o=rpc("system","info");append("Система",{{"Uptime",val(o,"uptime")}},result_.systems);});
       optional("Интерфейсы",[&]{auto o=rpc("network.interface","dump");for(const auto& row:require_array(o,"interface"))append("Интерфейс",{{"Имя",val(row,"interface")},{"Тип",val(row,"proto")},{"Работает",val(row,"up")},{"Адреса",addresses(row)}},result_.interfaces);});
       dhcp();
    }catch(...){logout();throw;}logout();
 }
public:
 Reader(const std::string& user,const std::string& secret,RouterHttp http,std::stop_token stop):http_(std::move(http)),stop_(stop),user_(user),secret_(secret){basic_=dav_basic_token(user,secret);}
 ~Reader(){wipe(token_);wipe(basic_);}
 RouterObservation run(RouterKind kind){check(stop_);if(kind==RouterKind::routeros)routeros();else if(kind==RouterKind::openwrt)openwrt();else throw Error("Неизвестный тип роутера");check(stop_);
   if(result_.systems+result_.interfaces+result_.leases>max_rows){result_.partial=true;result_.facts.push_back({"Лимит","warning","Показаны первые 512 строк",0});}
   return std::move(result_);
 }
};
}
RouterEndpoint router_endpoint(RouterKind kind,const std::string& raw){
 if(kind!=RouterKind::routeros&&kind!=RouterKind::openwrt)throw std::invalid_argument("Неизвестный тип роутера");
 auto input=trim(raw);if(input.size()>128||input.find_first_of("?#")!=std::string::npos)throw std::invalid_argument("Неверный адрес API");
 auto url=Url::parse(input);if(!url.secure()||url.path!="/"||url.host.find(':')!=std::string::npos)throw std::invalid_argument("Только HTTPS-адрес частного IPv4 без пути");
 auto ip=Subnet4::ip(url.host);if(Subnet4::text(ip)!=url.host||!((ip>>24)==10||(ip>>20)==0xac1||(ip>>16)==0xc0a8||ip==0x7f000001))throw std::invalid_argument("Только собственная LAN или локальная лаборатория");
 return {kind,url};
}
std::string router_ca_pem(std::string bytes){
 if(bytes.empty()||bytes.size()>256*1024)throw std::invalid_argument("PEM: размер сертификата вне допустимого диапазона");
 auto data=trim(std::move(bytes));constexpr std::string_view start="-----BEGIN CERTIFICATE-----",end="-----END CERTIFICATE-----";
 if(!data.starts_with(start)||!data.ends_with(end)||data.size()<=start.size()+end.size())throw std::invalid_argument("Требуется один публичный сертификат PEM (не приватный ключ)");
 auto middle=std::string_view(data).substr(start.size(),data.size()-start.size()-end.size());std::size_t encoded=0;bool padding=false;unsigned pads=0;
 for(unsigned char c:middle){if(c=='\n'||c=='\r'||c==' '||c=='\t')continue;
     if(c=='='){padding=true;++pads;if(pads>2)throw std::invalid_argument("Некорректный PEM");}
     else if(padding||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='+'||c=='/'))throw std::invalid_argument("Только один сертификат PEM");
     ++encoded;
 }
 if(encoded<32||encoded%4!=0)throw std::invalid_argument("Некорректный PEM");
 return data+"\n";
}
void validate_router_credentials(const std::string& user,const std::string& secret){
 if(user.empty()||user.size()>128||secret.size()>512||user.find(':')!=std::string::npos||has_control(user)||has_control(secret))throw std::invalid_argument("Проверьте логин и пароль владельца");
}
RouterObservation read_router(RouterKind kind,const std::string& user,const std::string& secret,RouterHttp http,std::stop_token stop){
 validate_router_credentials(user,secret);if(!http)throw std::invalid_argument("Нет транспорта API");
 try{return Reader(user,secret,std::move(http),stop).run(kind);}catch(const Error&){throw;}catch(const Json::exception&){throw Error("Некорректный JSON API роутера");}
}
namespace {
bool valid_scope_digest(std::string_view value){return value.size()==64&&std::all_of(value.begin(),value.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
}
bool RouterScopeGuard::observe(const RouterScopeEvidence& now)noexcept{
    if(drifted_)return false;
    try{
        if(initial_.raw_key.empty()||now.raw_key!=initial_.raw_key||now.loopback!=initial_.loopback||
           (!learned_network_.empty()&&(!valid_scope_digest(learned_network_)||now.network_digest!=learned_network_))){drifted_=true;return false;}
        if(learned_network_.empty()&&!now.network_digest.empty()){if(!valid_scope_digest(now.network_digest)){drifted_=true;return false;}learned_network_=now.network_digest;}
        return true;
    }catch(...){drifted_=true;return false;}
}
bool RouterScopeGuard::comparable()const noexcept{return !drifted_&&!initial_.raw_key.empty()&&valid_scope_digest(initial_.network_digest);}
std::string router_scope_material(const RouterEndpoint& endpoint,std::string_view trust,std::string_view network_digest,std::string_view leaf_digest){
    if((trust!="system"&&!valid_scope_digest(trust))||!valid_scope_digest(network_digest)||!valid_scope_digest(leaf_digest))return {};
    const auto canonical=router_endpoint(endpoint.kind,endpoint.origin.string());
    return Json::array({canonical.kind==RouterKind::routeros?"routeros":"openwrt",canonical.origin.origin(),std::string(trust),std::string(network_digest),std::string(leaf_digest)}).dump();
}
namespace {std::optional<std::string> router_fact_digest(const Report& report,std::string_view stage){std::optional<std::string> value;for(const auto& f:report.facts)if(f.stage==stage){if(value||f.state!="observed"||!valid_scope_digest(f.detail))return {};value=f.detail;}return value;}}
std::optional<std::string> router_snapshot_scope(const Report& report){return router_fact_digest(report,"TLS leaf SHA-256")?router_fact_digest(report,"Router scope receipt"):std::nullopt;}
bool router_reports_comparable(const Report& before,const Report& after){
    auto valid=[](const Report& r){return r.state==TaskState::completed&&r.result=="router_read"&&(r.title=="Роутер · RouterOS"||r.title=="Роутер · OpenWrt");};
    auto a=router_snapshot_scope(before),b=router_snapshot_scope(after);
    return valid(before)&&valid(after)&&a&&b&&*a==*b&&router_fact_digest(before,"TLS leaf SHA-256")==router_fact_digest(after,"TLS leaf SHA-256")&&before.title==after.title&&before.target==after.target&&before.route==after.route&&before.id!=after.id&&before.started<=after.started;
}
Report compare_router_reports(const Report& before,const Report& after){
 if(!router_reports_comparable(before,after))throw std::invalid_argument("Для сравнения нужны два полных снимка одной точки, доверия TLS и подтверждённой локальной сети");
 using Key=std::pair<std::string,std::string>;
 auto rows=[](const Report& r){std::multiset<Key> out;for(const auto& f:r.facts)if(f.state=="observed"&&(f.stage=="Система"||f.stage=="Интерфейс"||f.stage=="DHCP"))out.emplace(f.stage,f.detail);return out;};
 auto a=rows(before),b=rows(after);std::vector<Key> missing,added;
 std::set_difference(a.begin(),a.end(),b.begin(),b.end(),std::back_inserter(missing));std::set_difference(b.begin(),b.end(),a.begin(),a.end(),std::back_inserter(added));
 Report result;result.title="Роутер · сравнение снимков";result.target=after.target;result.route=after.route;result.started=utc_now();result.finished=result.started;result.state=TaskState::completed;result.result="router_compare";
 result.facts.push_back({"Сравнение","observed",before.started+" → "+after.started+" · новых строк "+std::to_string(added.size())+" · отсутствующих "+std::to_string(missing.size())+". Это разница наблюдений, а не подтверждение удаления устройства.",0});
 for(auto& [stage,detail]:added)if(result.facts.size()<512)result.facts.push_back({stage,"observed","Добавлено в наблюдении: "+detail,0});
 for(auto& [stage,detail]:missing)if(result.facts.size()<512)result.facts.push_back({stage,"observed","Нет в новом наблюдении: "+detail,0});
 if(added.size()+missing.size()+1>512)result.facts.push_back({"Лимит","warning","Показаны первые 511 различий",0});return result;
}

}
