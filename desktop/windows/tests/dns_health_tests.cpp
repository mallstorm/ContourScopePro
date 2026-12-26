#include "contour/dns_health.hpp"
#include <iostream>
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
int main(){try{
    auto q=dns_wire_query("ChatGPT.com",1);
    auto a=response(q,1);rr(a,ptr,1,ipv4);
    require(dns_wire_answer(q,a).addresses==1,"A answer");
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
    std::cout<<"PASS DNS wire A/AAAA, matching question, CNAME, NODATA, NXDOMAIN, truncation, malformed, unrelated answers\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
