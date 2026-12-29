#include "contour/ip_lookup_win.hpp"
#include "contour/network_scope_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("endpoint and expected state required");
    auto url=Url::parse(argv[1]);std::string expected=argv[2];
    if(expected=="reject"){
        bool rejected=false;try{(void)lookup_document(url,1024);}catch(...){rejected=true;}
        if(!rejected)throw std::runtime_error("Invalid JSON/TLS accepted");
    }else{
        auto result=lookup_document(url,1024);
        if(expected=="redirect"){if(result.status!=302||result.location!="/lookup")throw std::runtime_error("Redirect silently followed or invalid");}
        else if(expected=="ip"){if(result.status!=200||parse_public_ip_response(result.body,LookupKind::ipv4)!="1.1.1.1")throw std::runtime_error("IP response mismatch");if(result.local_source!="127.0.0.1"&&result.local_source!="::1"&&result.local_source!="::ffff:127.0.0.1")throw std::runtime_error("Actual owned HTTPS local socket not observed");std::cout<<"PASS real owned HTTPS local socket "<<result.local_source<<" (fixture payload, not public reachability)\n";const auto scope=observe_network_scope();bool guid=false;for(const auto& adapter:scope.adapters)if(adapter.up&&(adapter.index||adapter.ipv6_index)&&!network_interface_guid(adapter.index?adapter.index:adapter.ipv6_index).empty())guid=true;if(!scope.observed_ms||scope.adapters.empty()||!guid||!scope.has_local_socket_source(result.local_source))throw std::runtime_error("Actual passive adapter/GUID observation absent");if(!scope.route_digest.empty()&&!current_network_receipt(scope.route_digest,scope.route_digest,true,false))throw std::runtime_error("Invalid passive route receipt");for(const auto& row:scope.lan)if(row.key.empty()||!current_network_receipt(row.digest,row.digest,true,false))throw std::runtime_error("Invalid passive LAN receipt");std::cout<<"PASS actual passive adapter GUID and "<<scope.lan.size()<<" verified LAN scope receipts; NLM route "<<(scope.route_digest.empty()?"unknown":"observed")<<"; no external request\n";}
        else if(expected=="rdap"){if(result.status!=200||rdap_registration(result.body,parse_lookup_target("1.1.1.1")).empty())throw std::runtime_error("RDAP response mismatch");}
        else throw std::runtime_error("Unhandled fixture state");
    }
    std::stop_source cancelled;cancelled.request_stop();bool stopped=false;try{(void)lookup_document(url,1024,cancelled.get_token());}catch(...){stopped=true;}if(!stopped)throw std::runtime_error("Pre-cancel ignored");
    std::cout<<"PASS native HTTPS JSON lookup "<<expected<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}catch(...){return 1;}}
