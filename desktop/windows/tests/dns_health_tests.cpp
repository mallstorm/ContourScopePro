#include "contour/dns_health.hpp"
#include "contour/dns_availability.hpp"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <stdexcept>
using namespace contour;
namespace {
void require(bool ok,const char* context){if(!ok)throw std::runtime_error(context);}
void put(std::string& s,unsigned x){s.push_back(static_cast<char>(x>>8));s.push_back(static_cast<char>(x));}
std::string response(std::string q,unsigned count,unsigned flags=0x8180){q[2]=static_cast<char>(flags>>8);q[3]=static_cast<char>(flags);q[6]=static_cast<char>(count>>8);q[7]=static_cast<char>(count);return q;}
void rr(std::string& s,const std::string& owner,unsigned type,const std::string& data){s+=owner;put(s,type);put(s,1);put(s,0);put(s,60);put(s,static_cast<unsigned>(data.size()));s+=data;}
const std::string ptr("\xc0\x0c",2),ipv4("\x01\x02\x03\x04",4),alias("\x05""alias""\x07""example""\x03""com""\x00",19);
template<class F>void rejected(F f){bool bad=false;try{f();}catch(...){bad=true;}require(bad,"malformed or mismatched DNS accepted");}
}
int main(int argc,char** argv){try{
    auto q=dns_wire_query("ChatGPT.com",1);
    auto a=response(q,1);rr(a,ptr,1,ipv4);
    require(dns_wire_answer(q,a).addresses==1&&dns_wire_answer(q,a).values==std::vector<std::string>{"1.2.3.4"},"A answer and exact IP");
    auto q6=dns_wire_query("chatgpt.com",28),a6=response(q6,1);rr(a6,ptr,28,std::string(16,'a'));
    require(dns_wire_answer(q6,a6).addresses==1,"AAAA answer");
    auto nx=response(q,0,0x8183);require(dns_wire_answer(q,nx).rcode==3,"NXDOMAIN");
    auto empty=response(q,0);require(dns_wire_answer(q,empty).addresses==0,"NODATA");
    auto ca=response(q,2);rr(ca,ptr,5,alias);rr(ca,alias,1,ipv4);
    require(dns_wire_answer(q,ca).addresses==1,"CNAME chain");
    auto unrelated=response(q,1);rr(unrelated,alias,1,ipv4);
    require(dns_wire_answer(q,unrelated).addresses==0,"unrelated record must not pass");
    auto tc=response(q,0,0x8380);require(dns_wire_answer(q,tc).truncated,"truncation");
    rejected([&]{dns_wire_answer(q6,a);});
    rejected([&]{auto bad=a;bad.pop_back();dns_wire_answer(q,bad);});
    rejected([&]{auto bad=a;bad[0]=1;dns_wire_answer(q,bad);});
    rejected([&]{auto bad=response(q,1);rr(bad,ptr,1,"xxx");dns_wire_answer(q,bad);});
    rejected([&]{auto bad=response(q,1);rr(bad,std::string("\xc0\xff",2),1,ipv4);dns_wire_answer(q,bad);});
    rejected([&]{dns_wire_query("*.chatgpt.com",1);});
    Json reg={{"version",1},{"updated","2026-12-25T22:30:50Z"},{"providers",Json::array({Json{{"id","fixture"},{"name","Fixture"},{"enabled",false},{"protocols",{{"doh","https://resolver.example.com/dns-query"}}}}})}};
    validate_dns_registry(reg);
    for(const std::string endpoint:{"http://resolver.example.com/dns-query","https://127.0.0.1/dns-query","https://[::1]/dns-query","https://router.local/dns-query","https://user@resolver.example.com/dns-query","https://resolver.example.com/dns-query#secret"})
        rejected([&]{auto bad=reg;bad["providers"][0]["protocols"]["doh"]=endpoint;validate_dns_registry(bad);});
    rejected([&]{auto bad=reg;bad["providers"].push_back(bad["providers"][0]);validate_dns_registry(bad);});
    rejected([&]{auto bad=reg;bad["version"]=2;validate_dns_registry(bad);});
    auto dot=parse_secure_dns_endpoint("tls://dns.example.com:8853",SecureDnsTransport::dot),doq=parse_secure_dns_endpoint("quic://[2606:4700:4700::1111]",SecureDnsTransport::doq);
    require(dot.host=="dns.example.com"&&dot.port==8853&&doq.port==853&&doq.host=="2606:4700:4700::1111","Secure DNS endpoint parsing");
    require(parse_secure_dns_endpoint("dns.example.com",SecureDnsTransport::doq).port==853,"Default DoQ port");
    for(auto raw:{"https://dns.example.com","dns.example.com/path","user@dns.example.com","127.0.0.1","[::1]","hidden.onion","dns.example.com:0","dns.example.com?x=y"})
        rejected([&]{parse_secure_dns_endpoint(raw,SecureDnsTransport::dot);});
    rejected([&]{dns_wire_query("private.onion",1);});
    reg["providers"][0]["protocols"]["dot"]="dns.example.com";reg["providers"][0]["protocols"]["doq"]="quic://dns.example.com:853";validate_dns_registry(reg);
    rejected([&]{auto bad=reg;bad["providers"][0]["protocols"]["dot"]="192.168.1.1";validate_dns_registry(bad);});
    const auto cfg=secure_dns_probe_config(dot,"chatgpt.com",18530);
    require(cfg["inbounds"][0]["listen"]=="127.0.0.1"&&cfg["dns"]["servers"][1]["type"]=="tls"&&cfg["dns"]["servers"][1]["tls"]["insecure"]==false,"Strict TLS probe config");
    require(cfg["dns"]["rules"][0]["domain"][0]=="chatgpt.com"&&cfg["dns"]["rules"][1]["action"]=="reject"&&cfg["route"]["final"]=="deny","Scoped no fallback DNS probe");
    rejected([&]{secure_dns_probe_config(dot,"private.i2p",18530);});
    for(auto endpoint:{dot,doq}){
        endpoint.pinned_peer="1.1.1.1";auto pinned=secure_dns_probe_config(endpoint,"chatgpt.com",18530);auto server=pinned["dns"]["servers"][1];
        require(server["server"]=="1.1.1.1"&&server["tls"]["server_name"]==endpoint.host&&server["tls"]["insecure"]==false&&!server.contains("domain_resolver"),"Numeric bootstrap pin preserves certificate identity");
        auto bridge=secure_dns_route_config(endpoint,{"chatgpt.com","openai.com"},18531);require(bridge["dns"]["servers"].size()==1&&bridge["dns"]["servers"][0]["server"]=="1.1.1.1"&&bridge["dns"]["rules"][0]["domain_suffix"]==Json::array({".chatgpt.com",".openai.com"})&&!bridge["route"].contains("default_domain_resolver"),"Scoped bridge, no bootstrap DNS at runtime");
        endpoint.pinned_peer="127.0.0.1";rejected([&]{secure_dns_probe_config(endpoint,"chatgpt.com",18530);});
    }
    DnsHealth ok;ok.state=DnsHealthState::answered;ok.request_attempted=ok.valid_resolver_reply=true;ok.latency_ms=40;
    DnsHealth fail;fail.state=DnsHealthState::transport_error;fail.request_attempted=fail.upstream_nonresponse=true;fail.latency_ms=500;
    auto ambiguous=fail;ambiguous.upstream_nonresponse=false;ambiguous.state=DnsHealthState::dns_error;ambiguous.rcode=2;auto valid_nx=ambiguous;valid_nx.rcode=3;valid_nx.valid_resolver_reply=true;
    auto cancelled=fail;cancelled.state=DnsHealthState::cancelled;auto local_failure=fail;local_failure.request_attempted=false;local_failure.upstream_nonresponse=false;auto tls_failure=fail;tls_failure.upstream_nonresponse=false;auto local_crash=tls_failure;auto local_timeout=tls_failure;auto http403=fail;http403.http_code=403;auto http429=fail;http429.http_code=429;auto http503=fail;http503.http_code=503;
    DnsAvailabilityProvider provider{"fixture",{{"doh","https://fixture.example/dns-query",{fail,fail}},{"dot","fixture.example",{fail,fail}},{"doq","fixture.example",{fail,fail}}}};
    require(!dns_provider_quarantine(provider,false)&&dns_provider_quarantine(provider,true),"All transports twice, only independent control permits quarantine");
    for(auto bad:{ambiguous,valid_nx,cancelled,local_failure,tls_failure,local_crash,local_timeout,http403,http429,http503,ok}){auto row=provider;row.transports[1].attempts[1]=bad;require(!dns_provider_quarantine(row,true),"Ambiguity/valid reply/cancelled cannot quarantine provider");}
    auto dispatch=provider;std::vector<std::string> visited;require(observe_dns_availability(dispatch,[&](const auto& transport,const std::string& domain){visited.push_back(transport.transport+"|"+domain);return transport.transport=="doh"?ok:fail;},[] {return true;})&&visited==std::vector<std::string>{"doh|example.com","dot|example.com","dot|example.net","doq|example.com","doq|example.net"},"Actual dispatcher visits selected transports and repeats failed neutral query only");
    visited.clear();require(!observe_dns_availability(dispatch,[&](const auto&,const std::string& domain){visited.push_back(domain);return cancelled;},[]{return true;})&&visited.size()==1,"Canceled provider scan stops dispatch");
    auto ledger=fresh_dns_ledger();const std::string network(64,'a'),other(64,'b');
    record_dns_availability(ledger,network,{provider},false,"2026-12-29");require(ledger==fresh_dns_ledger(),"Uncontrolled results never mutate ledger");
    record_dns_availability(ledger,network,{provider},true,"2026-12-29");require(dns_quarantined(ledger,network,"fixture",dns_endpoint_signature(provider))&&!dns_quarantined(ledger,other,"fixture",dns_endpoint_signature(provider)),"Network-bound quarantine");
    auto changed=provider;changed.transports[0].endpoint="https://changed.example/dns-query";require(!dns_quarantined(ledger,network,"fixture",dns_endpoint_signature(changed)),"Changed registry endpoint invalidates quarantine");
    provider.transports[0].attempts={ok};provider.transports[1].attempts={valid_nx};provider.transports[2].attempts={ambiguous};record_dns_availability(ledger,network,{provider},true,"2026-12-29");
    auto rating=dns_measured_rating(ledger,network,"fixture","doh",provider.transports[0].endpoint);require(rating.usable==1&&rating.total==3&&rating.median_ms==40&&!dns_quarantined(ledger,network,"fixture",dns_endpoint_signature(provider)),"Actual observation counts and real response clears quarantine");
    auto unknown=dns_measured_rating(ledger,other,"fixture","doh",provider.transports[0].endpoint);require(!unknown.total&&unknown.median_ms==-1,"No invented rating");
    for(int n=0;n<30;++n)record_dns_availability(ledger,network,{provider},true,"2026-12-29");rating=dns_measured_rating(ledger,network,"fixture","doh",provider.transports[0].endpoint);require(rating.total==20&&rating.usable==20,"Bounded accumulated real observations");
    clear_dns_quarantine(ledger,network,"fixture");require(!dns_quarantined(ledger,network,"fixture",dns_endpoint_signature(provider)),"Explicit re-enable clears scope quarantine");
    const auto custom_id=std::string("custom-dns-12345678-1234-1234-1234-123456789abc");
    auto custom_doh=parse_custom_dns_endpoint("https://dns.example.com:443/custom/dns-query","doh");require(custom_doh.transport==SecureDnsTransport::doh&&custom_doh.host=="dns.example.com"&&custom_doh.https_path=="/custom/dns-query"&&canonical_custom_dns_endpoint(custom_doh)=="https://dns.example.com/custom/dns-query","Custom DNS HTTPS path normalization");
    auto custom_dot=parse_custom_dns_endpoint("tls://dns.example.com","dot");require(canonical_custom_dns_endpoint(custom_dot)=="tls://dns.example.com:853","Custom DoT normalization");
    for(auto input:{"http://dns.example.com/dns-query","https://127.0.0.1/dns-query","https://192.168.1.1/dns-query","https://dns.example.com:53/dns-query","https://dns.example.com/dns-query?key=secret","https://dns.example.com/dns-query#part","https://user@dns.example.com/dns-query","https://dns.example.com/../dns-query","https://dns.example.com/%2e%2e/dns-query","https://dns.example.com/"}){bool denied=false;try{(void)parse_custom_dns_endpoint(input,"doh");}catch(...){denied=true;}require(denied,"Unsafe custom DoH accepted");}
    for(auto input:{"127.0.0.1:853","192.168.1.1:853","dns.example.com:53","tls://dns.example.com/path","tls://user@dns.example.com"}){bool denied=false;try{(void)parse_custom_dns_endpoint(input,"dot");}catch(...){denied=true;}require(denied,"Unsafe custom DoT accepted");}
    for(auto unpinned:{custom_doh,custom_dot}){bool denied=false;try{(void)secure_dns_probe_config(unpinned,"chatgpt.com",18530);}catch(...){denied=true;}require(denied,"Strict custom probe missing pin accepted");unpinned.pinned_peer="127.0.0.1";denied=false;try{(void)secure_dns_probe_config(unpinned,"chatgpt.com",18530);}catch(...){denied=true;}require(denied,"Strict custom probe private pin accepted");}
    custom_doh.pinned_peer="8.8.8.8";auto custom_cfg=secure_dns_probe_config(custom_doh,"chatgpt.com",18530);auto server=custom_cfg["dns"]["servers"][0];
    require(custom_cfg["dns"]["servers"].size()==1&&server["type"]=="https"&&server["server"]=="8.8.8.8"&&server["path"]=="/custom/dns-query"&&server["tls"]["server_name"]=="dns.example.com"&&server["tls"]["insecure"]==false&&!server.contains("domain_resolver")&&!custom_cfg["route"].contains("default_domain_resolver"),"Pinned custom DoH TLS/path/no bootstrap fallback");
    custom_dot.pinned_peer="8.8.8.8";auto strict_dot_cfg=secure_dns_probe_config(custom_dot,"chatgpt.com",18530);require(strict_dot_cfg["dns"]["servers"].size()==1&&strict_dot_cfg["dns"]["servers"][0]["type"]=="tls"&&strict_dot_cfg["dns"]["servers"][0]["server"]=="8.8.8.8"&&!strict_dot_cfg["route"].contains("default_domain_resolver"),"Pinned strict custom DoT has no bootstrap resolver in serving configuration");
    auto routes=secure_dns_route_config(custom_doh,{"chatgpt.com"},18530);require(routes["dns"]["servers"].size()==1&&routes["dns"]["servers"][0]["server"]=="8.8.8.8","Custom DoH route numeric peer only");
    auto custom_rows=encode_custom_dns_profiles({{custom_id,"Owned custom","dot","dns.example.com"}});auto decoded_custom=decode_custom_dns_profiles(custom_rows);require(decoded_custom.size()==1&&decoded_custom[0].endpoint=="tls://dns.example.com:853","Protected local schema exact");
    Json base_registry={{"version",1},{"updated","2026-12-29T00:00:00Z"},{"providers",Json::array({Json{{"id","builtin"},{"name","Built-in"},{"enabled",true},{"protocols",{{"doh","https://dns.example.net/dns-query"}}}}})}};
    auto merged_custom=merge_custom_dns_registry(base_registry,decoded_custom);require(merged_custom["providers"].size()==2&&merged_custom["providers"][1]["protocols"].contains("dot")&&!merged_custom["providers"][1]["protocols"].contains("doh")&&!merged_custom["providers"][1]["enabled"].get<bool>()&&base_registry["providers"].size()==1,"Local DoT-only profile not remote registry mutation");
    base_registry["providers"][0]["id"]=custom_id;bool denied_custom=false;try{validate_dns_registry(base_registry);}catch(...){denied_custom=true;}require(denied_custom,"Remote registry reserved namespace hijack");
    std::cout<<"PASS strict custom DNS endpoints, exact local schema and pinned DoH TLS/path/no fallback\n";
    if(argc==3&&std::string(argv[1])=="--emit-secure"){auto dir=std::filesystem::path(argv[2]);std::filesystem::create_directories(dir);for(auto transport:{SecureDnsTransport::dot,SecureDnsTransport::doq}){
        auto endpoint=parse_secure_dns_endpoint("127.0.0.1:1853",transport,false);std::ofstream out(dir/(transport==SecureDnsTransport::dot?"dot.json":"doq.json"));out<<secure_dns_probe_config(endpoint,"chatgpt.com",18530).dump();require(bool(out),"Fixture write");}}
    if(argc==3&&std::string(argv[1])=="--registry"){std::ifstream in(argv[2]);Json registry;in>>registry;validate_dns_registry(registry);}
    std::cout<<"PASS DNS wire A/AAAA, matching question, CNAME, NODATA, NXDOMAIN, truncation, malformed, unrelated answers\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
