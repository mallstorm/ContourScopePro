#include "contour/dns_health.hpp"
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
    if(argc==3&&std::string(argv[1])=="--emit-secure"){auto dir=std::filesystem::path(argv[2]);std::filesystem::create_directories(dir);for(auto transport:{SecureDnsTransport::dot,SecureDnsTransport::doq}){
        auto endpoint=parse_secure_dns_endpoint("127.0.0.1:1853",transport,false);std::ofstream out(dir/(transport==SecureDnsTransport::dot?"dot.json":"doq.json"));out<<secure_dns_probe_config(endpoint,"chatgpt.com",18530).dump();require(bool(out),"Fixture write");}}
    if(argc==3&&std::string(argv[1])=="--registry"){std::ifstream in(argv[2]);Json registry;in>>registry;validate_dns_registry(registry);}
    std::cout<<"PASS DNS wire A/AAAA, matching question, CNAME, NODATA, NXDOMAIN, truncation, malformed, unrelated answers\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
