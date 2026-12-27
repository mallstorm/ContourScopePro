#include "contour/mdns_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::runtime_error("fixture port required");auto port=static_cast<unsigned short>(std::stoi(argv[1]));auto found=mdns_loopback_fixture(port);
        require(found.responses>=3&&found.rejected>=2,"real UDP responses and refusal not observed");require(found.services.size()==2,"service count not confirmed");
        bool http=false,extra=false;
        for(const auto& item:found.services){require(item.responder=="127.0.0.1"&&item.service.ipv4==std::vector<std::string>{"127.0.0.1"},"foreign address not filtered");
            auto type=mdns_display(item.service.type);if(type=="_http._tcp.local"&&item.service.port==8080)http=true;if(type=="_contour._tcp.local"&&item.service.port==12345)extra=true;}
        require(http&&extra,"known and discovered service missing");
        std::stop_source stop;stop.request_stop();bool cancelled=false;try{mdns_loopback_fixture(port,stop.get_token());}catch(const std::exception&){cancelled=true;}require(cancelled,"cancel ignored");
        std::cout<<"PASS native UDP DNS-SD legacy query, meta discovery follow-up, actual PTR/SRV/A, wrong ID/source refusal, off-scope filter and cancellation\n";return 0;
    }catch(const std::exception& e){std::cerr<<"mDNS fixture failure: "<<e.what()<<"\n";return 1;}
}
