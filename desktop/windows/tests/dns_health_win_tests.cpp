#include "contour/dns_health.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("endpoint and expectation required");
    auto url=Url::parse(argv[1]);std::string expected=argv[2];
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
