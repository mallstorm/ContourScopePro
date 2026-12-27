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
    std::cout<<"PASS strict TUN config, exact executable paths and fail-closed reserve routing\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
