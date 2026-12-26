#include "contour/tunnel_request.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {void need(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}}
int main(int argc,char** argv){try{
    Json registry={{"providers",Json::array({Json{{"id","magic"},{"enabled",true},{"protocols",{{"doh","https://example.net/dns-query"}}}}})}};
    Json req={{"schema",1},{"fallback","block"},{"dns","cloudflare"},{"dns_via_default",false},{"cards",Json::array({
        Json{{"mode","smart-dns"},{"executables",Json::array({"C:/Apps/ChatGPT.exe"})},{"domains",Json::array({"chatgpt.com"})},{"provider","magic"}},
        Json{{"mode","dpi"},{"executables",Json::array()},{"domains",Json::array({"youtube.com"})},{"port",1080u}},
        Json{{"mode","tor"},{"executables",Json::array({"C:/Apps/browser.exe"})},{"domains",Json::array()},{"port",9050u}}
    })}};
    auto process=[](const std::string& path){return normalize_process_route_path(path);};
    auto module=[](const std::string& mode,unsigned short port){
        if(mode=="dpi"&&port==1080)return std::string("C:/Contour/Modules/dpi/ciadpi.exe");
        if(mode=="tor"&&port==9050)return std::string("C:/Contour/Modules/tor/tor.exe");
        throw std::runtime_error("Unverified module listener");
    };
    auto parse=[&](const Json& value){return parse_tunnel_request(value,registry,"Contour-test","12345678-1234-1234-1234-123456789abc",process,module);};
    auto options=parse(req);need(options.cards.size()==3&&options.internal_direct.size()==2&&options.smart_dns.size()==1,"Semantic plan");
    registry["providers"][0]["enabled"]=false;need(parse(req).smart_dns.size()==1,"explicit card may select a registry provider disabled by default");registry["providers"][0]["enabled"]=true;
    auto cfg=tunnel_config(options);auto rules=cfg.at("routing").at("rules");
    need(rules[2]["process"][0]=="C:/Contour/Modules/dpi/ciadpi.exe"&&rules[2]["outboundTag"]=="internal-module-direct","Verified module escape before domain routes");
    bool udp=false,tcp=false;
    for(auto& r:rules){if(r.contains("domain")&&r["domain"]==Json::array({"domain:youtube.com"})){
        if(r.value("network","")=="udp"&&r.value("outboundTag","")=="deny")udp=true;
        if(r.value("network","")=="tcp"&&r.value("outboundTag","")!="deny")tcp=true;
    }}
    need(udp&&tcp,"TCP-only local gateway must deny UDP explicitly");
    need(cfg["dns"]["hosts"].contains("domain:onion")&&cfg["dns"]["hosts"].contains("domain:i2p"),"Private network names must not reach ordinary DNS");
    auto rejects=[&](Json bad){bool failed=false;try{parse(bad);}catch(...){failed=true;}need(failed,"Malformed or unsafe plan accepted");};
    auto bad=req;bad["command"]="run";rejects(bad);
    bad=req;bad["cards"][1]["port"]=1081u;rejects(bad);
    bad=req;bad["cards"][1]["domains"]=Json::array({"abc.onion"});rejects(bad);
    bad=req;bad["cards"][0]["provider"]="missing";rejects(bad);
    bad=req;bad["dns_via_default"]=true;rejects(bad);
    bad=req;bad["cards"][0]["executables"]=Json::array({"C:/Contour/Modules/dpi/ciadpi.exe"});rejects(bad);
    bad=req;bad["cards"][1]["mode"]="i2p";rejects(bad);

    auto with_reserve=req;with_reserve["cards"].push_back(Json{{"mode","server"},{"executables",Json::array()},{"domains",Json::array({"example.net"})},{"profile","socks5://127.0.0.1:1070"},{"reserves",Json::array({"socks5://127.0.0.1:1071"})}});
    auto reserve_opts=parse(with_reserve);need(reserve_opts.cards.back().reserves.size()==1&&tunnel_config(reserve_opts)["routing"]["balancers"].size()==2,"Automatic reserves compile");
    bad=with_reserve;bad["cards"].back()["reserves"]=Json::array({"socks5://127.0.0.1:1070"});rejects(bad);
    bad=with_reserve;bad["cards"].back()["reserves"]=Json::array({"direct"});rejects(bad);
    bad=req;bad["cards"][1]["reserves"]=Json::array({"socks5://127.0.0.1:1071"});rejects(bad);
    if(argc==3&&std::string(argv[1])=="--emit"){std::ofstream f(argv[2],std::ios::binary);f<<cfg.dump(2);need(bool(f),"Config fixture write");}
    std::cout<<"PASS semantic tunnel plan, verified modules, TCP-only deny, private DNS and fail-closed validation\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL tunnel request: "<<e.what()<<"\n";return 1;}}
