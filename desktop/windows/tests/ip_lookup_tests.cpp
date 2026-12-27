#include "contour/ip_lookup.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
void need(bool ok,const char* label){if(!ok)throw std::runtime_error(label);}
template<class F>void reject(F f,const char* label){bool got=false;try{f();}catch(...){got=true;}need(got,label);}
Json bootstrap(std::initializer_list<Json> services){Json rows=Json::array();for(const auto& s:services)rows.push_back(s);return {{"version","1.0"},{"services",rows}};}
Json service(const char* range,const char* endpoint){return Json::array({Json::array({range}),Json::array({endpoint})});}
}
int main(){try{
    auto ip=parse_lookup_target("8.8.8.8"),v6=parse_lookup_target("2001:4860:4860::8888"),as=parse_lookup_target("as13335");
    need(ip.kind==LookupKind::ipv4&&ip.public_scope&&v6.public_scope&&as.asn==13335&&as.canonical=="AS13335","address parser");
    for(const std::string private_value:{"127.0.0.1","192.168.1.2","10.1.2.3","::1","fc00::1","2001:db8::1","AS64512","AS4200000000"})need(!parse_lookup_target(private_value).public_scope,"special/local target");
    for(const std::string malformed:{"8.8.8","008.8.8.8","example.org","https://8.8.8.8","2001:4860::1/64","fe80::1%12","AS4294967296","AS001","1234"})reject([&]{parse_lookup_target(malformed);},"malformed target accepted");
    auto a=bootstrap({service("0.0.0.0/0","https://rdap.afrinic.net/rdap/"),service("8.0.0.0/8","https://rdap.arin.net/registry/"),service("8.8.0.0/16","https://rdap.db.ripe.net/")});
    auto x=rdap_query_url(a,ip);need(x.host=="rdap.db.ripe.net"&&x.path=="/ip/8.8.8.8","longest v4 prefix");
    auto b=bootstrap({service("2000::/3","https://rdap.apnic.net/"),service("2001:4800::/23","https://rdap.arin.net/registry/")});
    need(rdap_query_url(b,v6).host=="rdap.arin.net","longest v6 prefix");
    auto c=bootstrap({service("1-65500","https://rdap.arin.net/registry/"),service("13335","https://rdap.db.ripe.net/")});
    need(rdap_query_url(c,as).path=="/autnum/13335","narrowest ASN range");
    auto bad=bootstrap({service("8.0.0.0/8","https://rdap.arin.net/registry/"),service("8.8.0.0/16","https://router.local/")});reject([&]{rdap_query_url(bad,ip);},"unsupported most-specific allocation should not fall back");
    bad=bootstrap({service("8.0.0.0/8","https://rdap.arin.net/registry/"),service("8.0.0.0/8","https://rdap.apnic.net/")});reject([&]{rdap_query_url(bad,ip);},"conflicting equal authority");
    reject([&]{rdap_query_url(a,parse_lookup_target("192.168.0.1"));},"private RDAP query");
    need(rdap_redirect_url(x,"https://rdap.arin.net/registry/ip/8.8.8.8",ip).host=="rdap.arin.net","official referral");
    for(const auto* url:{"http://rdap.arin.net/registry/ip/8.8.8.8","https://127.0.0.1/ip/8.8.8.8","https://rdap.arin.net/registry/ip/1.1.1.1","https://rdap.arin.net/registry/ip/8.8.8.8?x=1"})reject([&]{rdap_redirect_url(x,url,ip);},"unsafe referral");
    Json rdap={{"objectClassName","ip network"},{"startAddress","8.8.8.0"},{"endAddress","8.8.8.255"},{"name","EXAMPLE NET"},{"country","US"},{"entities",Json::array({Json{{"vcardArray","SECRET_CONTACT"}}})}};
    auto facts=rdap_registration(rdap,ip);std::string joined;for(const auto& f:facts)joined+=f.detail+"\n";
    need(joined.find("EXAMPLE NET")!=std::string::npos&&joined.find("SECRET_CONTACT")==std::string::npos&&joined.find("страна регистрации")!=std::string::npos,"registration fields only");
    auto wrong=rdap;wrong["startAddress"]="9.9.9.0";wrong["endAddress"]="9.9.9.255";reject([&]{rdap_registration(wrong,ip);},"unrelated IP response");
    Json autnum={{"objectClassName","autnum"},{"startAutnum",13335},{"endAutnum",13335},{"name","AS NAME"}};need(rdap_registration(autnum,as).size()==2,"ASN registration");
    Json bgp={{"status","ok"},{"data",{{"prefix","8.8.8.0/24"},{"asns",Json::array({15169,"15169",12345})}}}};auto route=ripe_network_info(bgp,ip);need(route.size()==2&&route[1].detail=="AS15169, AS12345","BGP prefix and unique ASNs");
    bgp["data"]["prefix"]="9.9.9.0/24";reject([&]{ripe_network_info(bgp,ip);},"unrelated BGP route");
    need(parse_public_ip_response(Json{{"ip","8.8.8.8"}},LookupKind::ipv4)=="8.8.8.8","current route IP parse");
    reject([&]{parse_public_ip_response(Json{{"ip","127.0.0.1"}},LookupKind::ipv4);},"private result");reject([&]{parse_public_ip_response(Json{{"ip","8.8.8.8"}},LookupKind::ipv6);},"wrong IP family");
    Report public_ip;public_ip.title="Внешний IP";public_ip.facts={{"External IP","observed","8.8.8.8",1}};need(report_html(public_ip).find("8.8.8.8")==std::string::npos,"public client IP export redaction");
    std::cout<<"PASS RDAP IPv4/IPv6/ASN specificity, safe referral, matching result, BGP and IP privacy\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
