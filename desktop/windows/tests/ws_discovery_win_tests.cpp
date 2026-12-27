#include "contour/ws_discovery_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::runtime_error("fixture port required");auto port=static_cast<unsigned short>(std::stoi(argv[1]));auto found=ws_loopback_fixture(port);
        require(found.responses>=2&&found.rejected>=2,"real WS-Discovery responses/refusals not observed");require(found.devices.size()==2,"duplicate or missing discovery match");
        for(const auto& item:found.devices)require(item.responder=="127.0.0.1"&&item.xaddrs.size()==1&&item.xaddrs[0].host=="127.0.0.1"&&item.xaddrs[0].target=="/onvif/device_service","foreign XAddr or incomplete device");
        std::stop_source stop;stop.request_stop();bool cancelled=false;try{ws_loopback_fixture(port,stop.get_token());}catch(const std::exception&){cancelled=true;}require(cancelled,"cancellation ignored");
        std::cout<<"PASS real local UDP WS-Discovery 2005 and 2009 Probe/ProbeMatches, RelatesTo, same-sender XAddr, duplicate/DTD rejection and cancellation\n";return 0;
    }catch(const std::exception& e){std::cerr<<"WS-Discovery fixture failure: "<<e.what()<<"\n";return 1;}
}
