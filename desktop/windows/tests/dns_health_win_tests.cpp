#include "contour/dns_health.hpp"
#include "contour/profile_scan_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("endpoint and expectation required");
    auto url=Url::parse(argv[1]);std::string expected=argv[2];
    if(expected=="access"||expected=="access-reject"){
        auto target=Url::parse("https://contour-ci.example.com:"+std::to_string(url.port)+"/dns-service");
        auto a=probe_doh(url,target.host,1);
        if(expected=="access-reject"){
            if(a.state!=DnsHealthState::transport_error)throw std::runtime_error("untrusted resolver accepted");
            if(probe_dns_address_https_fixture(target,"127.0.0.1").state!=ProfileHealthState::unavailable)throw std::runtime_error("untrusted target accepted");
        }else{
            if(a.state!=DnsHealthState::answered||a.values.size()!=1||a.values[0]!="127.0.0.1")throw std::runtime_error("fixture DNS address not received: "+a.detail);
            auto result=probe_dns_address_https_fixture(target,a.values[0]);
            if(result.state!=ProfileHealthState::reachable||result.http_code!=403)throw std::runtime_error("exact DNS HTTPS HEAD not confirmed: "+result.detail);
            if(probe_dns_address_https(target,a.values[0]).state!=ProfileHealthState::unavailable)throw std::runtime_error("production accepted private address");
            std::stop_source stop;stop.request_stop();
            if(probe_dns_address_https_fixture(target,a.values[0],stop.get_token()).state!=ProfileHealthState::cancelled)throw std::runtime_error("cancel ignored");
            if(probe_dns_address_https_fixture(target,"127.0.0.2").state!=ProfileHealthState::unavailable)throw std::runtime_error("unexpected fixture address accepted");
        }
        std::cout<<"PASS DNS HTTPS exact address "<<expected<<"\n";return 0;
    }
    auto a=probe_doh(url,"chatgpt.com",1),aaaa=probe_doh(url,"chatgpt.com",28);
    if(expected=="answered"||expected=="answered_h2"){if(a.state!=DnsHealthState::answered||aaaa.state!=DnsHealthState::answered||a.addresses!=1||aaaa.addresses!=1)throw std::runtime_error(a.detail+" / "+aaaa.detail);if(expected=="answered_h2"&&(a.http_protocol!="HTTP/2"||aaaa.http_protocol!="HTTP/2"))throw std::runtime_error("HTTP/2 ALPN not negotiated: "+a.http_protocol+" / "+aaaa.http_protocol);}
    else if(expected=="no_address"){if(a.state!=DnsHealthState::no_address||aaaa.state!=DnsHealthState::no_address)throw std::runtime_error("unrelated answer passed");}
    else if(expected=="dns_error"){if(a.state!=DnsHealthState::dns_error||a.rcode!=3||aaaa.state!=DnsHealthState::dns_error)throw std::runtime_error("NXDOMAIN not distinguished");}
    else if(expected=="reject"){if(a.state!=DnsHealthState::transport_error||aaaa.state!=DnsHealthState::transport_error)throw std::runtime_error("invalid DoH accepted");}
    else throw std::runtime_error("unknown expected state");
    std::stop_source stop;stop.request_stop();
    if(probe_doh(url,"chatgpt.com",1,stop.get_token()).state!=DnsHealthState::cancelled)throw std::runtime_error("cancellation failed");
    std::cout<<"PASS native DoH test "<<expected<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
