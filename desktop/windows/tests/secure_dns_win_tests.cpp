#include "contour/dns_health.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=4)throw std::runtime_error("transport, endpoint, expectation required");
    const std::string transport=argv[1],expect=argv[3];if(transport!="dot"&&transport!="doq")throw std::runtime_error("unknown transport");
    auto endpoint=parse_secure_dns_endpoint(argv[2],transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq,false);
    for(auto type:{1,28}){
        auto r=probe_secure_dns(endpoint,"contour-owned-dns.test",static_cast<std::uint16_t>(type));
        if(expect=="answered"){
            const auto wanted=type==1?"203.0.113.9":Subnet6::text(Subnet6::parse("2001:db8::42").address);
            if(r.state!=DnsHealthState::answered||r.addresses!=1||r.values!=std::vector<std::string>{wanted}||r.http_protocol!=(transport=="dot"?"TLS/TCP":"QUIC/TLS"))throw std::runtime_error("Fixture response mismatch: "+r.detail);
        }
        else if(expect=="dns_error"){if(r.state!=DnsHealthState::dns_error||r.rcode!=3)throw std::runtime_error("NXDOMAIN not preserved: "+r.detail);}
        else if(expect=="reject"){if(r.state==DnsHealthState::answered||r.state==DnsHealthState::no_address)throw std::runtime_error("Untrusted transport returned valid data: "+r.detail);}
        else throw std::runtime_error("Unknown expectation");
    }
    std::stop_source stop;stop.request_stop();if(probe_secure_dns(endpoint,"contour-owned-dns.test",1,stop.get_token()).state!=DnsHealthState::cancelled)throw std::runtime_error("Cancellation failed");
    std::cout<<"PASS native "<<transport<<" "<<expect<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
