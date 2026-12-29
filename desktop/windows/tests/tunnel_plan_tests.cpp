#include "contour/tunnel_plan.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    auto need=[](bool v){if(!v)throw std::runtime_error("Tunnel plan invariant");};
    auto rejects=[&](auto fn){bool done=false;try{fn();}catch(...){done=true;}need(done);};
    TunnelOptions o;o.interface_name="Contour-test";o.guid="12345678-1234-1234-1234-123456789abc";o.doh_url="https://1.1.1.1/dns-query";
    o.dns_exit=GatewayProfile::parse("socks5://fixture:password@127.0.0.1:3128");
    o.cards={{"C:\\Program Files\\App\\app.exe",GatewayProfile::parse("direct")},{"D:/Tools/Other.exe",GatewayProfile::parse("vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls")},{"C:/Blocked/blocked.exe",std::nullopt}};
    const auto conf=tunnel_config(o);
    need(conf["inbounds"][0]["settings"]["autoSystemWfpBlockLeak"][0]=="all");
    need(conf["inbounds"][0]["settings"]["dns"][0]=="198.18.0.2"&&conf["inbounds"][0]["settings"]["dns"][1]=="fd89:434f:4e54::2");
    need(conf["routing"]["rules"][0]["outboundTag"]=="dns-exit");
    need(conf["routing"]["rules"][4]["process"][0]=="C:/Program Files/App/app.exe");
    need(conf["routing"]["rules"][2]["outboundTag"]=="deny"&&conf["routing"]["rules"][3]["outboundTag"]=="deny");
    need(conf["routing"]["rules"].back()["outboundTag"]=="deny");
    need(conf["outbounds"][0]["settings"]["firewall"][0]["action"]=="block");
    auto global=o;global.default_exit=o.dns_exit;need(tunnel_config(global)["routing"]["rules"].back()["outboundTag"]=="default-exit");
    need(service_domains("RuTube")==std::vector<std::string>{"rutube.ru"});
    auto with_domains=o;with_domains.cards.push_back({"",GatewayProfile::parse("direct"),service_domains("ChatGPT")});
    with_domains.smart_dns.push_back({"magicdns-ru","https://ru.magicdns.ru/dns-query",service_domains("ChatGPT")});
    auto dc=tunnel_config(with_domains);
    need(dc["dns"]["disableFallbackIfMatch"]==true&&dc["dns"]["servers"][0]["tag"]=="dns-smart-1");
    need(dc["routing"]["rules"][5]["domain"][0]=="domain:chatgpt.com");
    need(dc["inbounds"][0]["sniffing"]["routeOnly"]==true);
    auto conflict=with_domains;conflict.smart_dns.push_back({"other","https://example.com/dns-query",{"openai.com"}});rejects([&]{tunnel_config(conflict);});
    auto explicit_direct=o;explicit_direct.default_exit=GatewayProfile::parse("direct");explicit_direct.allow_direct_default=true;need(tunnel_config(explicit_direct)["routing"]["rules"].back()["outboundTag"]=="default-exit");
    auto bad=o;bad.default_exit=GatewayProfile::parse("direct");rejects([&]{tunnel_config(bad);});
    bad=o;bad.dns_exit=GatewayProfile::parse("direct");rejects([&]{tunnel_config(bad);});
    bad=o;bad.cards.push_back({"c:/program files/app/APP.exe",std::nullopt});rejects([&]{tunnel_config(bad);});
    bad=o;bad.doh_url="http://example.com/dns-query";rejects([&]{tunnel_config(bad);});
    for(auto path:{"chrome.exe","C:/","C:/../bad.exe","C:/local/../bad.exe","C:/bad/*.exe","C:/bad.exe:secret","//server/share/app.exe"})rejects([&]{normalize_process_route_path(path);});
    if(argc==3&&std::string(argv[1])=="--emit"){std::ofstream file(std::filesystem::path(argv[2]),std::ios::binary);file<<dc.dump(2);need(bool(file));}

    TunnelOptions reserve_plan=o;reserve_plan.cards.clear();reserve_plan.dns_exit=GatewayProfile::parse("socks5://127.0.0.1:3128");
    auto primary=GatewayProfile::parse("socks5://127.0.0.1:3128"),reserve=GatewayProfile::parse("socks5://127.0.0.1:3129");
    reserve_plan.cards.push_back({"",primary,{"route.contour.invalid"},false,{reserve}});
    reserve_plan.default_exit=GatewayProfile::parse("socks5://127.0.0.1:3130");
    auto rc=tunnel_config(reserve_plan);auto balances=rc["routing"]["balancers"];
    need(balances.size()==2&&balances[0]["fallbackTag"]=="reserve-loop-1"&&balances[1]["fallbackTag"]=="deny");
    need(rc["observatory"]["subjectSelector"]==Json::array({"observed-app-"}));
    need(rc["routing"]["rules"][2]["inboundTag"][0]=="reserve-in-1"&&rc["routing"]["rules"][2]["balancerTag"]=="reserve-1");
    need(rc["routing"]["rules"][5]["balancerTag"]=="primary-1"&&!rc["routing"]["rules"][5].contains("outboundTag"));
    auto same=reserve_plan;same.cards.push_back({"C:/Other.exe",primary,{},false,{reserve}});need(tunnel_config(same)["routing"]["balancers"].size()==2);
    auto invalid=reserve_plan;invalid.cards[0].reserves={primary};rejects([&]{tunnel_config(invalid);});
    invalid=reserve_plan;invalid.cards[0].reserves={GatewayProfile::parse("direct")};rejects([&]{tunnel_config(invalid);});
    invalid=reserve_plan;invalid.cards[0].exit=GatewayProfile::parse("direct");rejects([&]{tunnel_config(invalid);});
    if(argc==3&&std::string(argv[1])=="--emit-reserves"){std::ofstream file(std::filesystem::path(argv[2]),std::ios::binary);file<<rc.dump(2);need(bool(file));}
    auto private_plan=o;private_plan.cards.clear();private_plan.default_exit=GatewayProfile::parse("direct");private_plan.allow_direct_default=true;
    private_plan.cards.push_back({"C:/Apps/Chrome.exe",GatewayProfile::parse("socks5://127.0.0.1:9050"),{"onion"},true,{},"onion"});
    private_plan.cards.push_back({"C:/Apps/Chrome.exe",GatewayProfile::parse("socks5://127.0.0.1:4447"),{"i2p"},true,{},"i2p"});
    private_plan.cards.push_back({"C:/Apps/Chrome.exe",GatewayProfile::parse("direct"),{},false,{}});
    auto pc=tunnel_config(private_plan);
    need(pc["dns"]["hosts"].empty()&&pc["dns"]["servers"][0]["address"]=="fakedns"&&pc["dns"]["servers"][0]["domains"]==Json::array({"domain:onion","domain:i2p"}));
    need(pc["fakedns"].size()==2&&pc["inbounds"][0]["sniffing"]["destOverride"][3]=="fakedns"&&pc["inbounds"][0]["sniffing"]["routeOnly"]==true);
    need(pc["routing"]["rules"][2]["network"]=="udp"&&pc["routing"]["rules"][2]["outboundTag"]=="deny");
    need(pc["routing"]["rules"][3]["domain"][0]=="domain:onion"&&pc["routing"]["rules"][3]["network"]=="tcp");
    need(pc["routing"]["rules"][5]["domain"][0]=="domain:i2p"&&pc["routing"]["rules"][5]["network"]=="tcp");
    need(pc["routing"]["rules"][6]["domain"]==Json::array({"domain:onion","domain:i2p"})&&pc["routing"]["rules"][6]["outboundTag"]=="deny");
    need(pc["routing"]["rules"][7]["ip"].size()==2&&pc["routing"]["rules"][7]["outboundTag"]=="deny");
    auto invalid_private=private_plan;invalid_private.cards[0].private_namespace="";rejects([&]{tunnel_config(invalid_private);});
    invalid_private=private_plan;invalid_private.cards[1].domains={"example.com"};rejects([&]{tunnel_config(invalid_private);});
    invalid_private=private_plan;invalid_private.smart_dns.push_back({"fake","https://example.com/dns-query",{"example.onion"}});rejects([&]{tunnel_config(invalid_private);});
    need(normalize_card_domain(".I2P")=="i2p"&&normalize_card_domain("Example.Onion.")=="example.onion");
    if(argc==3&&std::string(argv[1])=="--emit-private-local"){auto local=private_plan;local.cards.pop_back();for(auto& card:local.cards)card.executable.clear();local.default_exit.reset();local.allow_direct_default=false;std::ofstream file(std::filesystem::path(argv[2]),std::ios::binary);file<<tunnel_config(local).dump(2);need(bool(file));}
    if(argc==3&&std::string(argv[1])=="--emit-private"){std::ofstream file(std::filesystem::path(argv[2]),std::ios::binary);file<<pc.dump(2);need(bool(file));}

    auto measured=o;measured.cards[0].card_id="card-direct";measured.cards[1].card_id="card-proxy";measured.cards[2].card_id="card-denied";
    auto more=measured.cards[0];more.executable="C:/Apps/Other.exe";measured.cards.push_back(more);
    std::vector<RouteTrafficGroup> groups;auto mc=tunnel_config(measured,&groups);
    need(groups.size()==2&&groups[0].card_ids==std::vector<std::string>{"card-direct"}&&groups[0].tags.size()==2&&groups[1].card_ids==std::vector<std::string>{"card-proxy"});
    auto shared_plan=same;shared_plan.cards[0].card_id="reserve-a";shared_plan.cards[1].card_id="reserve-b";std::vector<RouteTrafficGroup> actual_shared;auto shared_cfg=tunnel_config(shared_plan,&actual_shared);need(actual_shared.size()==1&&actual_shared[0].card_ids==std::vector<std::string>({"reserve-a","reserve-b"})&&actual_shared[0].tags==std::vector<std::string>({"observed-app-1-primary","observed-app-1-reserve-1"})&&shared_cfg["routing"]["balancers"].size()==2);
    const auto original=mc;const std::string password(48,'a');add_private_route_metrics(mc,18590,password);
    need(mc["metrics"].size()==1&&mc["metrics"]["tag"]=="contour-private-metrics-out"&&!mc["metrics"].contains("listen")&&!mc.contains("api"));
    need(mc["inbounds"][0]==original["inbounds"][0]&&mc["inbounds"].back()["listen"]=="127.0.0.1"&&mc["inbounds"].back()["settings"]["auth"]=="password"&&mc["inbounds"].back()["settings"]["udp"]==false);
    need(mc["routing"]["rules"][0]["inboundTag"]==Json::array({"contour-private-metrics-in"})&&mc["routing"]["rules"][0]["ip"]==Json::array({"127.0.0.1"})&&mc["routing"]["rules"][0]["port"]==1&&mc["routing"]["rules"][0]["network"]=="tcp"&&mc["routing"]["rules"][0]["outboundTag"]=="contour-private-metrics-out");
    need(mc["routing"]["rules"][1]["inboundTag"]==Json::array({"contour-private-metrics-in"})&&mc["routing"]["rules"][1]["outboundTag"]=="deny");
    for(std::size_t n=0;n<original["routing"]["rules"].size();++n)need(original["routing"]["rules"][n]==mc["routing"]["rules"][n+2]);
    rejects([&]{add_private_route_metrics(mc,18591,password);});rejects([&]{auto wrong=original;add_private_route_metrics(wrong,18591,"weak");});
    std::vector<RouteTrafficGroup> shared={{{"a"},{"app-1"}},{{"b"},{"app-1","app-2"}},{{"c"},{"app-3"}},{{"d"},{"app-4"}}};merge_route_traffic_groups(shared,{"c","d"});need(shared.size()==2&&shared[0].card_ids==std::vector<std::string>({"a","b"})&&shared[0].tags==std::vector<std::string>({"app-1","app-2"})&&shared[1].card_ids==std::vector<std::string>({"c","d"}));
    RouteTrafficAccumulator accumulator(shared);auto sample=[](std::uint64_t a,std::uint64_t b){Json stats={{"stats",{{"outbound",{{"app-1",{{"uplink",a},{"downlink",b}}},{"app-2",{{"uplink",10},{"downlink",20}}}}}}}};return stats.dump();};
    auto first=accumulator.observe(sample(100,200),1000);need(first.size()==2&&first[0].uplink==110&&first[0].downlink==220&&!first[0].up_per_sec&&!first[1].uplink);
    auto next=accumulator.observe(sample(300,600),3000);need(next[0].uplink==310&&next[0].downlink==620&&next[0].up_per_sec==100&&next[0].down_per_sec==200&&!next[1].downlink);
    auto wire=encode_route_traffic(next);need(wire.dump().find("app-1")==std::string::npos&&decode_route_traffic(wire)[0].card_ids==std::vector<std::string>({"a","b"}));
    auto malformed=wire;malformed[1]["cards"]=Json::array({"a"});rejects([&]{decode_route_traffic(malformed);});malformed=wire;malformed[0]["up"]=-1;rejects([&]{decode_route_traffic(malformed);});
    auto reset=accumulator.observe(sample(3,4),5000);need(reset[0].uplink==13&&!reset[0].up_per_sec);
    auto missing=accumulator.observe("{\"stats\":{\"outbound\":{}}}",7000);need(!missing[0].uplink&&!missing[0].up_per_sec);
    auto fresh=accumulator.observe(sample(30,40),9000);need(fresh[0].uplink==40&&!fresh[0].up_per_sec);
    auto dup=accumulator.observe("{\"stats\":{\"outbound\":{\"app-1\":{\"uplink\":1,\"uplink\":9,\"downlink\":2},\"app-2\":{\"uplink\":10,\"downlink\":20}}}}",11000);need(!dup[0].uplink);
    auto later=accumulator.observe(sample(50,60),18000);need(later[0].uplink==60&&!later[0].up_per_sec);
    std::cout<<"PASS private metrics ingress deny-only escape, opaque shared card groups, bounded actual counter decoding/reset/missing/duplicate\n";
    std::cout<<"PASS strict TUN config, exact executable paths and fail-closed reserve routing\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
