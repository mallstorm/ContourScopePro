#include "contour/routing_cards_win.hpp"
#include "contour/route_check_scope.hpp"
#include "contour/dns_availability.hpp"
#include "contour/protected_settings.hpp"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {void need(bool yes,const char* msg){if(!yes)throw std::runtime_error(msg);}
struct Temp {std::filesystem::path dir=std::filesystem::temp_directory_path()/(L"contour-cards-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));~Temp(){std::error_code ec;std::filesystem::remove_all(dir,ec);}};
}
int main(){try{
    const std::set<std::string> exact={"chatgpt.com","claude.ai","contour-ci.example.com"};const auto plan=route_check_targets({"chatgpt.com","chatgpt.com","claude.ai.evil.test","*.claude.ai","127.0.0.1","router.local","contour-ci.example.com"},exact,8);need(plan.hosts==std::vector<std::string>{"chatgpt.com","contour-ci.example.com"}&&plan.total==6&&plan.skipped==4,"Route check exact known host scope changed");need(!route_check_complete_scope(plan,2,true,false),"Partial route check represented as full");const auto complete=route_check_targets({"chatgpt.com","claude.ai"},exact,8);need(route_check_complete_scope(complete,2,true,false)&&!route_check_complete_scope(complete,1,true,false)&&!route_check_complete_scope(complete,2,false,false)&&!route_check_complete_scope(complete,2,true,true),"Route check freshness/coverage gate changed");need(route_check_http(true,403).response&&!route_check_http(true,403).successful&&route_check_http(true,200).successful&&!route_check_http(false,200).response&&!route_check_http(true,0).response,"Route check HTTP evidence confused response and success");const auto bounded=route_check_targets({"chatgpt.com","claude.ai","contour-ci.example.com"},exact,2);need(bounded.hosts.size()==2&&bounded.skipped==1&&!route_check_complete_scope(bounded,2,true,false),"Route check bound falsely complete");
    Temp t;Store store(t.dir);
    save_profile(store,"socks5://fixture:private-password@127.0.0.1:3128");auto profiles=saved_profiles(store);need(profiles.size()==1,"Missing profile");auto id=profiles[0].id;
    need(profile_id(GatewayProfile::parse("socks5://fixture:private-password@127.0.0.1:3128#renamed"))==id,"Profile identity changed with label");
    RoutingCard chat;chat.id="chat";chat.name="ChatGPT";chat.domains=service_domains("ChatGPT");chat.mode=CardMode::smart_dns;chat.provider_id="magicdns-ru";save_routing_card(store,chat);
    RoutingCard yt;yt.id="yt";yt.name="YouTube";yt.domains=service_domains("YouTube");yt.mode=CardMode::server;yt.profile_id=id;save_routing_card(store,yt);
    auto all=routing_cards(store);need(all.size()==2&&all[0].domains.size()==4,"Cards not persisted");
    need(store.get("routing-cards-dpapi-v1").find("chatgpt.com")==std::string::npos,"Plaintext card stored");
    {Store observed(t.dir,true);const auto approved=routing_cards(observed).front();RouteCheckScopeGuard guard;need(guard.observe(route_check_card_matches(approved,routing_cards(observed).front()),true,false),"Exact persisted card rejected");auto changed=approved;changed.provider_id="magicdns";save_routing_card(store,changed);need(!guard.observe(route_check_card_matches(approved,routing_cards(observed).front()),true,false),"Changed persisted provider accepted");save_routing_card(store,approved);need(route_check_card_matches(approved,routing_cards(observed).front())&&!guard.observe(true,true,false),"A-B-A provider change revived approved batch");RouteCheckScopeGuard network;need(network.observe(true,true,false)&&!network.observe(true,false,false)&&!network.observe(true,true,false),"Network drift revived approved batch");RouteCheckScopeGuard cancelled;need(!cancelled.observe(true,true,true)&&!cancelled.observe(true,true,false),"Cancelled approved batch revived");std::cout<<"PASS exact persisted card and sticky provider/network/cancel scope before requests\n";}
    Json registry={{"providers",Json::array({Json{{"id","magicdns-ru"},{"protocols",{{"doh","https://ru.magicdns.ru/dns-query"}}}}})}};
    TunnelOptions base;base.interface_name="Contour-card-test";base.guid="12345678-1234-1234-1234-123456789abc";base.doh_url="https://1.1.1.1/dns-query";base.dns_exit=load_profile_by_id(store,id);
    auto options=compile_routing_cards(store,base,registry);need(options.cards.size()==2&&options.smart_dns.size()==1,"Card plan");
    need(tunnel_config(options)["dns"]["servers"][0]["address"]=="https://ru.magicdns.ru/dns-query","Smart DNS mapping");

    need(all[0].dns_transport=="doh","Legacy DoH default");registry["providers"][0]["protocols"]["dot"]="tls.example.net";registry["providers"][0]["protocols"]["doq"]="quic.example.net";
    for(const auto transport:{"dot","doq"}){chat.dns_transport=transport;save_routing_card(store,chat);need(routing_cards(store)[0].dns_transport==transport&&make_tunnel_request(store,"block","","google",false)["cards"][0]["dns_transport"]==transport,"Exact secure card stored and sent");auto secure=compile_routing_cards(store,base,registry);need(secure.smart_dns[0].transport==transport&&secure.smart_dns[0].doh_url==registry["providers"][0]["protocols"][transport].get<std::string>(),"Exact protected endpoint compiled");}
    chat.dns_transport="doh";save_routing_card(store,chat);
    save_profile(store,"socks5://reserve:private-other@127.0.0.1:3129");auto reserve_id=saved_profiles(store).back().id;yt.reserve={reserve_id};yt.auto_reserve=false;save_routing_card(store,yt);
    auto manual=compile_routing_cards(store,base,registry);need(manual.cards[1].reserves.empty(),"Manual primary should not start reserve monitor");
    yt.auto_reserve=true;save_routing_card(store,yt);
    auto automatic=compile_routing_cards(store,base,registry);need(automatic.cards[1].reserves.size()==1,"Persistent reserve list");
    auto semantic=make_tunnel_request(store,"block","","google",false);need(semantic["cards"][1]["reserves"].size()==1,"Semantic reserve list");
    yt.rotation_seconds=21600;save_routing_card(store,yt);
    need(routing_cards(store)[1].rotation_seconds==21600&&tunnel_card_pools(compile_routing_cards(store,base,registry)).size()==1,"Persisted timed card");
    semantic=make_tunnel_request(store,"block","","google",false);need(semantic["cards"][1]["rotation_seconds"]==21600&&semantic["cards"][1]["card_id"]=="yt","Timed card pipe schema with opaque ID");
    yt.rotation_seconds=0;yt.score_best=true;save_routing_card(store,yt);
    need(routing_cards(store)[1].score_best&&make_tunnel_request(store,"block","","google",false)["cards"][1]["score_best"]==true,"Persisted score card");
    yt.reserve.clear();yt.auto_reserve=false;yt.score_best=false;
    yt.mode=CardMode::dpi;yt.profile_id.clear();save_routing_card(store,yt);bool failed=false;try{compile_routing_cards(store,base,registry);}catch(...){failed=true;}need(failed,"Unavailable DPI silently routed direct");
    yt.enabled=false;save_routing_card(store,yt);need(compile_routing_cards(store,base,registry).cards.size()==1,"Disabled card active");
    yt.enabled=true;yt.mode=CardMode::server;yt.profile_id=id;save_routing_card(store,yt);remove_profile(store,0);
    failed=false;try{compile_routing_cards(store,base,registry);}catch(...){failed=true;}need(failed,"Missing profile silently replaced");
    delete_routing_card(store,"yt");need(routing_cards(store).size()==1,"Card removal");
    RoutingCard blocked;blocked.id="blocked";blocked.name="Blocked";blocked.domains={"example.invalid"};save_routing_card(store,blocked);
    auto request=make_tunnel_request(store,"block","","google",false);need(request["cards"].back()["mode"]=="block","Blocked card schema mismatch");
    RoutingCard i2p;i2p.id="i2p";i2p.name="Private";i2p.domains={".i2p"};i2p.mode=CardMode::i2p;save_routing_card(store,i2p);
    failed=false;try{make_tunnel_request(store,"block","","google",false);}catch(...){failed=true;}need(failed,"Missing I2P listener accepted");
    request=make_tunnel_request(store,"block","","google",false,0,0,4447);need(request["cards"].back()["mode"]=="i2p"&&request["cards"].back()["domains"][0]=="i2p"&&request["cards"].back()["port"]==4447,"I2P card and zone persist");
    i2p.domains={"wrong.onion"};failed=false;try{save_routing_card(store,i2p);}catch(...){failed=true;}need(failed,"Wrong private suffix allowed");
    {auto ledger=fresh_dns_ledger();DnsHealth failure;failure.state=DnsHealthState::transport_error;failure.request_attempted=failure.upstream_nonresponse=true;DnsAvailabilityProvider row{"owned",{{"doh","https://owned.example/dns-query",{failure,failure}}}};std::string network(64,'a');record_dns_availability(ledger,network,{row},true,"2026-12-29");write_protected_setting(store,"dns-health-ledger-v1",ledger);need(read_protected_setting(store,"dns-health-ledger-v1")==ledger&&store.get("dns-health-ledger-v1").find("owned.example")==std::string::npos,"Persistent DNS health stored encrypted, no plaintext endpoint");}
    {Temp custom_dir;Store local(custom_dir.dir);auto initial_runtime=local.get("runtime-intent-v1");auto doh=save_custom_dns_profile(local,{"","Owned DoH","doh","https://dns.example.com/custom-query"});auto dot=save_custom_dns_profile(local,{"","Owned DoT","dot","dns.example.net"});
        need(custom_dns_id(doh.id)&&custom_dns_id(dot.id)&&doh.id!=dot.id&&load_custom_dns_profiles(local).size()==2&&local.get("custom-dns-profiles-v1").find("dns.example")==std::string::npos,"Custom DNS DPAPI persistence");
        {Store reopened(custom_dir.dir,true);auto rows=load_custom_dns_profiles(reopened);need(rows.size()==2&&rows[0].endpoint==doh.endpoint&&rows[1].endpoint=="tls://dns.example.net:853","Custom DNS actual reopened transport endpoints");}
        RoutingCard custom;custom.name="Owned custom";custom.id="custom-card";custom.mode=CardMode::smart_dns;custom.domains={"example.com"};custom.provider_id=doh.id;save_routing_card(local,custom);auto request=make_tunnel_request(local,"direct","","system",false);need(request["cards"][0]["dns_endpoint"].get<std::string>()==doh.endpoint&&request["cards"][0]["provider"].get<std::string>()==doh.id&&local.get("runtime-intent-v1")==initial_runtime,"Custom assignment exact pipe and no runtime change");
        bool denied=false;try{delete_custom_dns_profile(local,doh.id);}catch(...){denied=true;}need(denied,"Referenced custom provider deleted");
        auto changed=doh;changed.endpoint="https://dns.example.com/other-query";auto saved=save_custom_dns_profile(local,changed);need(saved.id==doh.id&&make_tunnel_request(local,"direct","","system",false)["cards"][0]["dns_endpoint"].get<std::string>()==saved.endpoint&&local.get("runtime-intent-v1")==initial_runtime,"Explicit edit retained ID without activating");
        changed.transport="dot";changed.endpoint="dns.example.com";denied=false;try{save_custom_dns_profile(local,changed);}catch(...){denied=true;}need(denied,"Referenced custom transport changed in place");
        custom.provider_id=dot.id;custom.dns_transport="dot";save_routing_card(local,custom);delete_custom_dns_profile(local,doh.id);need(load_custom_dns_profiles(local).size()==1&&make_tunnel_request(local,"direct","","system",false)["cards"][0]["dns_endpoint"].get<std::string>()==dot.endpoint,"Explicit reassignment before delete");
        std::cout<<"PASS protected custom DoH/DoT persistence, exact assignment/edit/delete and unchanged runtime intent\n";}
    std::cout<<"PASS protected persistent cards, Smart DNS domain planning, unsupported/missing route fail closed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
