#include "contour/ws_discovery_win.hpp"
#include "contour/lan_services_win.hpp"
#include "contour/mdns_win.hpp"
#include "contour/ws_discovery_win.hpp"
#include <algorithm>
#include <filesystem>
#include <chrono>
#include <thread>
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){
    try{
        if(argc!=3)throw std::runtime_error("fixture port and owned receipt required");auto port=static_cast<unsigned short>(std::stoi(argv[1]));auto found=ws_loopback_fixture(port);
        require(found.responses>=2&&found.rejected>=2,"real WS-Discovery responses/refusals not observed");require(found.devices.size()==2,"duplicate or missing discovery match");
        for(const auto& item:found.devices)require(item.responder=="127.0.0.1"&&item.xaddrs.size()==1&&item.xaddrs[0].host=="127.0.0.1"&&item.xaddrs[0].target=="/onvif/device_service","foreign XAddr or incomplete device");
        auto declarations=lan_service_declarations({},found,nullptr);require(declarations==std::vector<LanServiceDeclaration>{{"127.0.0.1","WS-Discovery HTTP",8080,LanServiceTransport::tcp}},"actual typed WS declaration dedup failed");
        auto foreign=found;for(auto& x:foreign.devices)x.xaddrs={local_device_url("http://192.168.188.22/secret?token=hidden")};require(lan_service_declarations({},foreign,nullptr)==std::vector<LanServiceDeclaration>{{"127.0.0.1","WS-Discovery",0}},"foreign advertised URL became endpoint");
        unsigned owner_checks=0;bool revoked=false;try{(void)ws_loopback_fixture(port,{},[&]{if(++owner_checks<3)return true;const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);while(!std::filesystem::exists(argv[2])&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(20));if(!std::filesystem::exists(argv[2]))throw std::runtime_error("owned first datagram receipt missing");return false;});}catch(...){revoked=true;}require(revoked&&owner_checks==3&&std::filesystem::exists(argv[2]),"owner revocation before second datagram failed");
        std::cout<<"PASS typed actual WS dedup same-responder port, foreign URI no action, owner revoked before second UDP send\n";
        std::stop_source stop;stop.request_stop();bool cancelled=false;try{ws_loopback_fixture(port,stop.get_token());}catch(const std::exception&){cancelled=true;}require(cancelled,"cancellation ignored");
        std::cout<<"PASS real local UDP WS-Discovery 2005 and 2009 Probe/ProbeMatches, RelatesTo, same-sender XAddr, duplicate/DTD rejection and cancellation\n";return 0;
    }catch(const std::exception& e){std::cerr<<"WS-Discovery fixture failure: "<<e.what()<<"\n";return 1;}
}
