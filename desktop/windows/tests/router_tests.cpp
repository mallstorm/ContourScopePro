#include "contour/router.hpp"
#include "contour/dav_path.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
int count=0;
void ok(bool b,const char* message){++count;if(!b)throw std::runtime_error(message);}
template<class F>void reject(F f,const char* message){bool no=false;try{f();}catch(...){no=true;}ok(no,message);}
RouterHttpReply json(Json j){return {200,j.dump()};}
RouterHttpReply rpc(Json value){return json({{"jsonrpc","2.0"},{"id",1},{"result",Json::array({0,value})}});}
RouterHttpReply denied(int code){return json({{"jsonrpc","2.0"},{"id",1},{"result",Json::array({code})}});}
const std::string user="fixture-user",pass="secret-fixture-password",token="1234567890abcdef1234567890abcdef";
bool details(const RouterObservation& r,std::string_view value){return std::any_of(r.facts.begin(),r.facts.end(),[&](const auto& f){return f.detail.find(value)!=std::string::npos;});}
}
int main(){try{
 auto ep=router_endpoint(RouterKind::routeros,"https://192.168.1.1:8443");ok(ep.origin.host=="192.168.1.1"&&ep.origin.port==8443,"explicit private HTTPS");
 for(const auto* raw:{"http://192.168.1.1","https://8.8.8.8","https://169.254.169.254","https://127.0.0.2","https://router.local","https://192.168.1.1/api","https://foo:bar@192.168.1.1","https://192.168.1.1#secret","https://192.168.1.1?x"})reject([&]{router_endpoint(RouterKind::routeros,raw);},"invalid endpoint");
 const std::string pem="-----BEGIN CERTIFICATE-----\n"+std::string(32,'A')+"\n-----END CERTIFICATE-----";
 ok(router_ca_pem(pem).ends_with("\n"),"bounded one PEM certificate envelope");
 for(auto invalid:{std::string("-----BEGIN PRIVATE KEY-----"),pem+pem,pem+"x",std::string(256*1024+1,'A')})reject([&]{router_ca_pem(invalid);},"invalid PEM rejected");
 reject([&]{validate_router_credentials("bad:user",pass);},"username validation");
 reject([&]{validate_router_credentials(user,"\nsecret");},"password validation");
 std::vector<std::string> paths;
 auto read=[&](const std::string& path,bool basic,const std::string& body,std::stop_token){
   paths.push_back(path);ok(basic&&body.empty(),"RouterOS GET basic only");
   if(path=="/rest/system/identity")return json(Json{{"name","Owned-router"},{"password",pass}});
   if(path=="/rest/system/resource")return json(Json::array({Json{{"board-name","Owned board"},{"version","7.20"},{"uptime","1h"}}}));
   if(path=="/rest/interface")return json(Json::array({Json{{"name","ether1"},{"type","ether"},{"running","true"}}}));
   if(path=="/rest/ip/dhcp-server/lease")return json(Json::array({Json{{"host-name",pass+" "+user+" "+dav_basic_token(user,pass)},{"address","192.168.1.45"},{"mac-address","AA:BB:CC:DD:EE:FF"},{"status","bound"}}}));
   throw std::runtime_error("unexpected operation");};
 auto r=read_router(RouterKind::routeros,user,pass,read);ok(paths.size()==4&&r.systems==2&&r.interfaces==1&&r.leases==1&&!r.partial,"RouterOS full inventory");
 ok(details(r,"Owned-router")&&details(r,"AA:BB:CC:DD:EE:FF")&&!details(r,pass)&&!details(r,user)&&!details(r,dav_basic_token(user,pass)),"project only and redact exact credentials");
 auto partial=read_router(RouterKind::routeros,user,pass,[&](const auto& path,bool auth,const auto& body,std::stop_token st){if(path=="/rest/ip/dhcp-server/lease")return RouterHttpReply{403,"secret raw"};return read(path,auth,body,st);});ok(partial.partial&&partial.leases==0&&!details(partial,"secret raw"),"explicit missing ACL");
 for(auto code:{301,401,429,500})reject([&]{read_router(RouterKind::routeros,user,pass,[&](auto&&...){return RouterHttpReply{code,"{}"};});},"identity HTTP failure");
 reject([&]{read_router(RouterKind::routeros,user,pass,[](auto&&...){return RouterHttpReply{200,std::string(40,'[')+std::string(40,']')};});},"depth rejection");
 reject([&]{read_router(RouterKind::routeros,user,pass,[](auto&&...){return RouterHttpReply{200,std::string(1024*1024+1,'x')};});},"body limit");
 reject([&]{read_router(RouterKind::routeros,user,pass,[](auto&&...){return json(Json::array({Json{{"name","one"}},Json{{"name","two"}}}));});},"ambiguous identity");
 bool fallback=false,wrong_id=false,closed=false;std::vector<std::string> calls;
 auto ubus=[&](const std::string& path,bool basic,const std::string& body,std::stop_token){
    ok(path=="/ubus"&&!basic&&!body.empty(),"fixed ubus POST");
    auto j=Json::parse(body);auto& p=j["params"];auto object=p[1].get<std::string>(),method=p[2].get<std::string>();calls.push_back(object+"."+method);
    if(object=="session"&&method=="login"){ok(p[0]==std::string(32,'0')&&p[3]["username"]==user&&p[3]["password"]==pass&&p[3]["timeout"]==60,"login owner and expiry");return rpc(Json{{"ubus_rpc_session",token}});}
    ok(p[0]==token,"session bound");
    if(object=="session"&&method=="destroy"){closed=true;ok(p[3]["ubus_rpc_session"]==token,"logout exact session");return rpc(Json::object());}
    if(wrong_id)return json(Json{{"jsonrpc","2.0"},{"id",2},{"result",Json::array({0,Json::object()})}});
    if(object=="system"&&method=="board")return rpc(Json{{"hostname","Owned OpenWrt"},{"model","Fixture"},{"release",Json{{"distribution","OpenWrt"},{"version","24.10"}}}});
    if(object=="system"&&method=="info")return rpc(Json{{"uptime",100}});
    if(object=="network.interface"&&method=="dump")return rpc(Json{{"interface",Json::array({Json{{"interface","lan"},{"proto","static"},{"up",true},{"ipv4-address",Json::array({Json{{"address","192.168.1.1"}}})}}})}});
    if(object=="luci-rpc"&&method=="getDHCPLeases"){ok(p[3]["family"]==4,"only IPv4 leases");if(fallback)return denied(6);return rpc(Json{{"dhcp_leases",Json::array({Json{{"hostname",token},{"ipaddr","192.168.1.50"},{"mac","12:34:56:78:90:AB"}}})}});}
    if(object=="dhcp"&&method=="ipv4leases")return rpc(Json{{"device",Json{{"lan",Json{{"leases",Json::array({Json{{"hostname","device-one"},{"address","192.168.1.60"}},Json{{"hostname","device-two"},{"ipaddr","192.168.1.61"}}})}}}}}});
    throw std::runtime_error("unexpected RPC");};
 auto open=read_router(RouterKind::openwrt,user,pass,ubus);ok(closed&&calls.size()==6&&open.interfaces==1&&open.leases==1&&!open.partial&&!details(open,token)&&details(open,"LuCI"),"OpenWrt live session projection");
 fallback=true;closed=false;calls.clear();auto older=read_router(RouterKind::openwrt,user,pass,ubus);ok(closed&&calls.size()==7&&older.leases==2&&details(older,"odhcpd")&&details(older,"192.168.1.61"),"fallback only unsupported/ACL, old and new fields");
 wrong_id=true;closed=false;reject([&]{read_router(RouterKind::openwrt,user,pass,ubus);},"RPC ID mismatch");ok(closed,"logout on failed inventory");
 std::stop_source stop;stop.request_stop();int traffic=0;reject([&]{read_router(RouterKind::routeros,user,pass,[&](auto&&...){++traffic;return json("{}");},stop.get_token());},"cancelled");ok(traffic==0,"no traffic before cancel");
 const std::string scope_a(64,'a'),scope_b(64,'b');
 RouterScopeGuard stable({"guid|source/24",scope_a,false});ok(stable.observe({"guid|source/24",scope_a,false})&&stable.comparable(),"same exact raw and NLM scope");
 ok(!stable.observe({"guid|source/24",scope_b,false})&&!stable.observe({"guid|source/24",scope_a,false})&&!stable.comparable(),"observed A-B-A remains rejected");
 RouterScopeGuard unknown({"guid|source/24","",false});ok(unknown.observe({"guid|source/24",scope_a,false})&&!unknown.comparable(),"manual unknown profile never becomes comparable");ok(!unknown.observe({"guid|source/24","",false})&&!unknown.observe({"guid|source/24",scope_a,false}),"learned first known profile, later loss sticky rejects");RouterScopeGuard unknown_raw({"guid|source/24","",false});ok(!unknown_raw.observe({"other-guid|source/24",scope_a,false}),"raw GUID drift rejects unknown-profile manual read");RouterScopeGuard learned({"guid|source/24","",false});ok(learned.observe({"guid|source/24",scope_a,false})&&!learned.observe({"guid|source/24",scope_b,false}),"learned known profile change rejects");
 RouterScopeGuard lost({"guid|source/24",scope_a,false});ok(!lost.observe({"guid|source/24","",false}),"known profile lost refuses further credentials");
 auto exact=router_endpoint(RouterKind::routeros,"https://192.168.1.1");
 auto material=router_scope_material(exact,"system",scope_a,scope_b);ok(!material.empty()&&material!=router_scope_material(exact,scope_b,scope_a,scope_b)&&material!=router_scope_material(exact,"system",scope_b,scope_b)&&material!=router_scope_material(exact,"system",scope_a,scope_a)&&material!=router_scope_material(router_endpoint(RouterKind::openwrt,"https://192.168.1.1"),"system",scope_a,scope_b)&&router_scope_material(exact,"bad",scope_a,scope_b).empty()&&router_scope_material(exact,"system",scope_a,"").empty(),"endpoint/kind/trust/network/actual leaf bound scope material");
 Report first;first.id=1;first.title="Роутер · RouterOS";first.target="https://192.168.1.1";first.route="LAN";first.started="2026-12-27T01:00:00Z";first.state=TaskState::completed;first.result="router_read";first.facts={{"DHCP","observed","one",0},{"Интерфейс","observed","LAN",0},{"Router scope receipt","observed",scope_a,0},{"TLS leaf SHA-256","observed",scope_b,0}};
 auto second=first;second.id=2;second.started="2026-12-27T01:01:00Z";second.facts[0].detail="two";
 auto diff=compare_router_reports(first,second);ok(diff.result=="router_compare"&&diff.facts.size()==3&&router_reports_comparable(first,second),"full same endpoint/trust and exact scope comparison");auto legacy=second;legacy.facts.pop_back();reject([&]{compare_router_reports(first,legacy);},"legacy unknown network not comparable");auto changed_scope=second;changed_scope.facts[2].detail=scope_b;reject([&]{compare_router_reports(first,changed_scope);},"same IP different confirmed network rejected");auto changed_leaf=second;changed_leaf.facts.back().detail=scope_a;reject([&]{compare_router_reports(first,changed_leaf);},"same scope hash but different actual leaf rejected");auto duplicate=second;duplicate.facts.push_back(duplicate.facts[2]);reject([&]{compare_router_reports(first,duplicate);},"ambiguous scope receipt rejected");auto trust_changed=second;trust_changed.route+=" other CA";reject([&]{compare_router_reports(first,trust_changed);},"different TLS trust rejected");second.result="router_partial";reject([&]{compare_router_reports(first,second);},"partial snapshot cannot imply device gone");second.result="router_read";second.target="https://192.168.2.1";reject([&]{compare_router_reports(first,second);},"different endpoint refused");
 std::cout<<"PASS "<<count<<" router policy and fixed API checks\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}
}
