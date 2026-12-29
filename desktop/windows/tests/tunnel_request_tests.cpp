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
        if(mode=="i2p"&&port==4447)return std::string("C:/Contour/Modules/i2p/i2pd.exe");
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
    need(!cfg["dns"]["hosts"].contains("domain:onion")&&cfg["dns"]["hosts"].contains("domain:i2p")&&cfg["dns"]["servers"][0]["address"]=="fakedns"&&cfg["dns"]["servers"][0]["domains"]==Json::array({"domain:onion"}),"Private network uses only synthetic local DNS");
    auto rejects=[&](Json bad){bool failed=false;try{parse(bad);}catch(...){failed=true;}need(failed,"Malformed or unsafe plan accepted");};
    auto system_req=req;system_req["fallback"]="direct";system_req["dns"]="system";
    auto bind_system_fixture=[](TunnelOptions& opts){opts.runtime_system_dns={"192.0.2.53","2001:db8::53"};opts.runtime_egress_interface="ContourValidation";};
    auto system_opts=parse(system_req);bool missing_system_binding=false;try{(void)tunnel_config(system_opts);}catch(...){missing_system_binding=true;}need(missing_system_binding,"Runtime system DNS must not use localhost or implicit fallback");bind_system_fixture(system_opts);auto system_cfg=tunnel_config(system_opts);
    need(system_opts.system_common_dns&&system_cfg["dns"]["servers"][2]["address"]=="udp://192.0.2.53:53"&&system_cfg["dns"]["servers"][3]["address"]=="udp://[2001:db8::53]:53"&&system_cfg["inbounds"][0]["settings"]["autoOutboundsInterface"]=="ContourValidation","Direct common DNS uses only ordered explicit runtime peers/interface");
    need(system_cfg.dump().find("\"localhost\"")==std::string::npos,"No localhost recursion or hidden fallback");auto bad_dns=system_opts;bad_dns.runtime_system_dns={"localhost"};bool invalid_peer=false;try{(void)tunnel_config(bad_dns);}catch(...){invalid_peer=true;}need(invalid_peer,"Non-numeric resolver rejected");
    need(system_cfg["dns"]["servers"][1]["domains"]==Json::array({"domain:chatgpt.com"})&&system_cfg["dns"]["servers"][1]["skipFallback"]==true&&system_cfg["dns"]["disableFallbackIfMatch"]==true,"Smart DNS remains specific and cannot fall back to ordinary DNS");
    registry["providers"][0]["protocols"]["dot"]="dot.example.net:853";registry["providers"][0]["protocols"]["doq"]="quic.example.net:8853";
    for(const auto transport:{"dot","doq"}){auto secure=system_req;secure["cards"][0]["dns_transport"]=transport;auto opts=parse(secure);need(opts.smart_dns[0].transport==transport&&opts.smart_dns[0].doh_url==registry["providers"][0]["protocols"][transport].get<std::string>(),"Exact protected resolver endpoint");bool unbound=false;try{(void)tunnel_config(opts);}catch(...){unbound=true;}need(unbound,"Unbound protected policy cannot compile runtime configuration");bind_system_fixture(opts);opts.smart_dns[0].local_dns_port=12345;auto wired=tunnel_config(opts);need(wired["dns"]["servers"][1]["address"]=="tcp+local://127.0.0.1:12345"&&wired["dns"]["servers"][1]["skipFallback"]==true&&wired["dns"]["disableFallbackIfMatch"]==true,"Bound scoped bridge, no fallback");}
    auto invalid_transport=system_req;invalid_transport["cards"][0]["dns_transport"]="udp";rejects(invalid_transport);invalid_transport["cards"][0]["dns_transport"]="dot";registry["providers"][0]["protocols"].erase("dot");rejects(invalid_transport);invalid_transport=system_req;invalid_transport["cards"][1]["dns_transport"]="doq";rejects(invalid_transport);
    auto system_block=system_req;system_block["fallback"]="block";rejects(system_block);
    auto system_server=system_req;system_server["fallback"]="server";system_server["fallback_profile"]="socks5://127.0.0.1:3128";rejects(system_server);
    auto system_wrong=system_req;system_wrong["dns_via_default"]=true;rejects(system_wrong);
    auto bad=req;bad["command"]="run";rejects(bad);
    bad=req;bad["cards"][1]["port"]=1081u;rejects(bad);
    bad=req;bad["cards"][1]["domains"]=Json::array({"abc.onion"});rejects(bad);
    bad=req;bad["cards"][0]["provider"]="missing";rejects(bad);
    bad=req;bad["dns_via_default"]=true;rejects(bad);
    bad=req;bad["cards"][0]["executables"]=Json::array({"C:/Contour/Modules/dpi/ciadpi.exe"});rejects(bad);
    bad=req;bad["cards"][1]["mode"]="i2p";rejects(bad);

    auto private_req=req;private_req["cards"].push_back(Json{{"mode","i2p"},{"executables",Json::array({"C:/Apps/browser.exe"})},{"domains",Json::array({"i2p"})},{"port",4447u}});
    auto private_opts=parse(private_req);need(private_opts.internal_direct.size()==3&&private_opts.cards.back().private_namespace=="i2p","Verified I2P module bound");
    auto private_cfg=tunnel_config(private_opts);need(private_cfg["dns"]["servers"][0]["domains"]==Json::array({"domain:onion","domain:i2p"}),"Both private suffixes synthetic");
    bad=private_req;bad["cards"].back()["domains"]=Json::array({"normal.example"});rejects(bad);
    bad=private_req;bad["cards"].back()["domains"]=Json::array({"hidden.onion"});rejects(bad);
    bad=private_req;bad["cards"].back()["port"]=4448u;rejects(bad);
    auto with_reserve=req;with_reserve["cards"].push_back(Json{{"mode","server"},{"executables",Json::array()},{"domains",Json::array({"example.net"})},{"profile","socks5://127.0.0.1:1070"},{"reserves",Json::array({"socks5://127.0.0.1:1071"})}});
    auto reserve_opts=parse(with_reserve);need(reserve_opts.cards.back().reserves.size()==1&&tunnel_config(reserve_opts)["routing"]["balancers"].size()==2,"Automatic reserves compile");
    bad=with_reserve;bad["cards"].back()["reserves"]=Json::array({"socks5://127.0.0.1:1070"});rejects(bad);
    bad=with_reserve;bad["cards"].back()["reserves"]=Json::array({"direct"});rejects(bad);
    bad=req;bad["cards"][1]["reserves"]=Json::array({"socks5://127.0.0.1:1071"});rejects(bad);
    auto timed=with_reserve;timed["cards"].back()["rotation_seconds"]=10800u;
    auto timed_opts=parse(timed);auto groups=tunnel_card_pools(timed_opts);need(groups.size()==1&&groups[0].rotation_seconds==10800&&groups[0].profiles.size()==2,"Card timed interval and pool endpoints");
    auto copy=timed["cards"].back();copy["domains"]=Json::array({"example.org"});timed["cards"].push_back(copy);
    timed_opts=parse(timed);need(tunnel_card_pools(timed_opts).size()==1,"Same rotation group shared by distinct scopes");
    bool not_bound=false;try{(void)tunnel_config(timed_opts);}catch(...){not_bound=true;}need(not_bound,"Unbound rotation must not start ordinary route");
    const auto local=GatewayProfile::parse("socks5://contour:private-fixture-password@127.0.0.1:12080");
    auto rotated=tunnel_bind_card_pools(timed_opts,{local},{"C:/Contour/Modules/xray/xray.exe"});
    need(rotated.cards.back().tcp_only&&rotated.cards.back().reserves.empty()&&rotated.cards.back().rotation_seconds==0&&rotated.cards.back().exit->port==12080,"Rotation bound to verified TCP exit");
    auto rotated_cfg=tunnel_config(rotated);unsigned udp_denies=0,tcp_routes=0;
    for(const auto& r:rotated_cfg["routing"]["rules"]){if(r.contains("domain")&&(r["domain"]==Json::array({"domain:example.net"})||r["domain"]==Json::array({"domain:example.org"}))){udp_denies+=r.value("network","")=="udp"&&r.value("outboundTag","")=="deny";tcp_routes+=r.value("network","")=="tcp"&&r.value("outboundTag","")!="deny";}}
    need(udp_denies==2&&tcp_routes==2,"Both rotated domains deny UDP and route TCP only");
    bool unsafe_binding=false;try{(void)tunnel_bind_card_pools(timed_opts,{GatewayProfile::parse("socks5://127.0.0.1:12080")},{"C:/Contour/Modules/xray/xray.exe"});}catch(...){unsafe_binding=true;}need(unsafe_binding,"Unauthenticated pool binding rejected");
    bad=with_reserve;bad["cards"].back()["score_best"]=true;need(tunnel_card_pools(parse(bad))[0].score_best,"Score policy decoded");
    bad["cards"].back()["rotation_seconds"]=600u;rejects(bad);
    bad=timed;bad["cards"].back()["rotation_seconds"]=599u;rejects(bad);
    bad=timed;bad["cards"].back().erase("reserves");rejects(bad);
    bad=timed;bad["cards"].back()["rotation_seconds"]=-1;rejects(bad);
    bad=timed;bad["cards"][0]["score_best"]=true;rejects(bad);
    bad=timed;bad["cards"].back()["executables"]=Json::array({"C:/ContourValidation/Modules/xray/xray.exe"});rejects(bad);
    auto identity=with_reserve;identity["cards"].back()["card_id"]="card-alpha";identity["cards"].back()["rotation_seconds"]=600u;
    auto second=identity["cards"].back();second["card_id"]="card-beta";second["domains"]=Json::array({"example.org"});identity["cards"].push_back(second);
    auto identified=parse(identity);auto mapped=tunnel_card_pools(identified);
    need(mapped.size()==1&&mapped[0].card_ids==std::vector<std::string>({"card-alpha","card-beta"}),"Shared group maps opaque IDs only");
    bad=identity;bad["cards"].back()["card_id"]="card-alpha";rejects(bad);
    bad=identity;bad["cards"].back()["card_id"]="socks5://private@secret";rejects(bad);
    bad=identity;bad["cards"].back()["card_id"]="";rejects(bad);
    auto multi=identity;multi["cards"].back()["executables"]=Json::array({"C:/Apps/A.exe","C:/Apps/B.exe"});auto multi_groups=tunnel_card_pools(parse(multi));
    need(multi_groups.size()==1&&multi_groups[0].card_ids.size()==2,"Expanded executable id deduplicated");
    CardPoolTelemetry timer;timer.card_ids={"card-alpha"};timer.rotation_seconds=600;timer.count=2;timer.preferred=1;
    CardPoolTelemetry score;score.card_ids={"card-beta"};score.score_best=true;score.count=2;score.preferred=0;score.ratings={{82,80,5,5,true},{0,-1,0,2,false}};
    auto wire=encode_card_pool_telemetry({timer,score});auto decoded=decode_card_pool_telemetry(Json::parse(wire.dump()));
    need(decoded.size()==2&&decoded[0].preferred==1&&decoded[0].ratings.empty()&&decoded[1].ratings[0].score==82&&decoded[1].ratings[1].median_ms==-1,"Bounded measured telemetry round trip");
    auto bad_status=[&](Json value){bool denied=false;try{(void)decode_card_pool_telemetry(value);}catch(...){denied=true;}need(denied,"Invalid pool status accepted");};
    auto malformed=wire;malformed[0]["profile"]="private-uri";bad_status(malformed);
    malformed=wire;malformed[0]["preferred"]=2u;bad_status(malformed);
    malformed=wire;malformed[1]["ratings"][0]["score"]=101u;bad_status(malformed);
    malformed=wire;malformed[1]["ratings"][0]["checks"]=1u;bad_status(malformed);
    malformed=wire;malformed[1]["ratings"][0]["eligible"]=false;bad_status(malformed);
    malformed=wire;malformed[1]["cards"]=Json::array({"card-alpha"});bad_status(malformed);
    malformed=wire;malformed[1]["ratings"][1]["median_ms"]=10;bad_status(malformed);
    malformed=wire;malformed[0]["ratings"]=wire[1]["ratings"];bad_status(malformed);
    malformed=wire;malformed[0]["cards"]=Json::array({"socks5://private@secret"});bad_status(malformed);
    score.preferred.reset();score.ratings={{0,-1,0,0,false},{0,-1,0,0,false}};need(!decode_card_pool_telemetry(encode_card_pool_telemetry({score}))[0].preferred,"No observations must not imply selected exit");
    const auto custom_id=std::string("custom-dns-12345678-1234-1234-1234-123456789abc");auto custom=req;custom["cards"][0]["provider"]=custom_id;custom["cards"][0]["dns_transport"]="doh";custom["cards"][0]["dns_endpoint"]="https://dns.example.com/custom-dns";
    auto custom_plan=parse(custom);need(custom_plan.smart_dns.size()==1&&smart_dns_uses_bridge(custom_plan.smart_dns[0])&&custom_plan.smart_dns[0].doh_url=="https://dns.example.com/custom-dns","Elevated custom DoH semantic and bridge");
    bool custom_unbound=false;try{(void)tunnel_config(custom_plan);}catch(...){custom_unbound=true;}need(custom_unbound,"Custom DoH must not bypass owned bridge");
    custom_plan.smart_dns[0].local_dns_port=18530;auto custom_cfg=tunnel_config(custom_plan);need(custom_cfg["dns"]["servers"][0]["address"]=="fakedns"&&custom_cfg["dns"]["servers"][0]["domains"]==Json::array({"domain:onion"}),"Custom configuration preserves private synthetic DNS");std::size_t scoped_count=0;for(const auto& server:custom_cfg["dns"]["servers"]){if(server.is_object()&&server.value("tag","")=="dns-smart-1"){++scoped_count;need(server["address"]=="tcp+local://127.0.0.1:18530"&&server["domains"]==Json::array({"domain:chatgpt.com"})&&server["skipFallback"]==true,"Exact custom scoped bridge endpoint and domain");}}need(scoped_count==1&&custom_cfg["dns"]["disableFallbackIfMatch"]==true&&custom_cfg.dump().find("https://dns.example.com/custom-dns")==std::string::npos,"Custom DoH routed to owned scoped bridge without fallback or raw endpoint");
    auto custom_dot=custom;custom_dot["cards"][0]["dns_transport"]="dot";custom_dot["cards"][0]["dns_endpoint"]="tls://dns.example.com:853";need(smart_dns_uses_bridge(parse(custom_dot).smart_dns[0]),"Elevated DoT-only custom plan");
    bad=custom;bad["cards"][0].erase("dns_endpoint");rejects(bad);bad=custom;bad["cards"][0]["provider"]="magic";rejects(bad);
    bad=custom;bad["cards"][0]["provider"]="custom-dns-invalid";rejects(bad);
    bad=custom;bad["cards"][0]["dns_endpoint"]="https://127.0.0.1/dns-query";rejects(bad);
    bad=custom;bad["cards"][0]["dns_endpoint"]="https://dns.example.com/query?secret=value";rejects(bad);
    bad=custom;bad["cards"][0]["dns_transport"]="doq";rejects(bad);
    bad=custom;bad["cards"][0]["dns_endpoint"]="https://dns.example.com:443/custom-dns";rejects(bad);
    std::cout<<"PASS elevated custom DNS endpoint validation, no built-in override or unbound direct path\n";
    auto alt=req;alt["cards"].push_back(Json{{"mode","server"},{"executables",Json::array()},{"domains",Json::array({"example.net"})},{"profile","socks4://fixture@127.0.0.1:11080"}});
    auto alternate=parse(alt);need(tunnel_bridge_profiles(alternate).size()==1,"Alternate core selected");
    bool unresolved=false;try{(void)tunnel_config(alternate);}catch(...){unresolved=true;}need(unresolved,"Unbound alternate core leaked into Xray config");
    auto bound=tunnel_bind_bridge(alternate,"C:/Contour/Modules/sing-box/sing-box.exe",{GatewayProfile::parse("socks5://bridge:safe-fixture-password@127.0.0.1:11081")});
    need(bound.cards.back().tcp_only&&bound.internal_direct.size()==3,"TCP-only alternate policy and owned process");
    auto bridge_cfg=tunnel_config(bound);bool blocked=false;for(const auto& rule:bridge_cfg["routing"]["rules"])if(rule.value("network","")=="udp"&&rule.value("outboundTag","")=="deny"&&rule.contains("domain")&&rule["domain"]==Json::array({"domain:example.net"}))blocked=true;need(blocked,"Alternate TCP-only UDP denied");
    bad=alt;bad["fallback"]="server";bad["fallback_profile"]="socks4://127.0.0.1:11080";rejects(bad);
    bad=alt;bad["cards"].back()["reserves"]=Json::array({"socks5://127.0.0.1:11083"});rejects(bad);
    if(argc==3&&(std::string(argv[1])=="--emit"||std::string(argv[1])=="--emit-system")){std::ofstream f(argv[2],std::ios::binary);f<<(std::string(argv[1])=="--emit-system"?system_cfg:cfg).dump(2);need(bool(f),"Config fixture write");}
    std::cout<<"PASS semantic tunnel plan, verified modules, TCP-only deny, private DNS and fail-closed validation\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL tunnel request: "<<e.what()<<"\n";return 1;}}
