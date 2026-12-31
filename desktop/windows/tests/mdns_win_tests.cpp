#include "contour/mdns_win.hpp"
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
        if(argc!=3)throw std::runtime_error("fixture port and owned receipt required");auto port=static_cast<unsigned short>(std::stoi(argv[1]));auto found=mdns_loopback_fixture(port);
        require(found.responses>=3&&found.rejected>=2,"real UDP responses and refusal not observed");require(found.services.size()==11,"service count not confirmed");
        bool http=false,extra=false;
        for(const auto& item:found.services){require(item.responder=="127.0.0.1"&&item.service.ipv4==std::vector<std::string>{"127.0.0.1"},"foreign address not filtered");
            auto type=mdns_display(item.service.type);if(type=="_http._tcp.local"&&item.service.port==8080)http=true;if(type=="_contour._tcp.local"&&item.service.port==12345)extra=true;}
        require(http&&extra,"known and discovered service missing");
        require(lan_service_receipt_current(1,180001,7,7)&&!lan_service_receipt_current(1,180002,7,7)&&!lan_service_receipt_current(100,99,7,7)&&!lan_service_receipt_current(0,1,7,7)&&!lan_service_receipt_current(1,2,7,8),"transient declaration lifetime/owner gate");
        require(lan_service_draft_current(0,100)&&!lan_service_draft_current(1,1)&&lan_service_draft_current(180001,180001)&&!lan_service_draft_current(180001,180002),"guided draft expiry/revocation never defaults to ordinary");
        require(lan_service_draft_after_navigation(180001,true)==180001&&lan_service_draft_after_navigation(180001,false)==1&&lan_service_draft_after_navigation(1,true)==1&&lan_service_draft_after_navigation(0,false)==0,"exact editor transition/leave cannot resurrect derived draft");
        auto declarations=lan_service_declarations(found,{},nullptr);require(declarations==std::vector<LanServiceDeclaration>{{"127.0.0.1","HTTP",8080,LanServiceTransport::tcp},{"127.0.0.1","RDP",3399,LanServiceTransport::tcp},{"127.0.0.1","RTSP",8559,LanServiceTransport::tcp},{"127.0.0.1","SNMP",1161,LanServiceTransport::udp},{"127.0.0.1","SSH",2222,LanServiceTransport::tcp},{"127.0.0.1","Telnet",2327,LanServiceTransport::tcp},{"127.0.0.1","VNC",5907,LanServiceTransport::tcp},{"127.0.0.1","VNC",5911,LanServiceTransport::tcp},{"127.0.0.1","mDNS",1161,LanServiceTransport::tcp},{"127.0.0.1","mDNS",12345,LanServiceTransport::tcp},{"127.0.0.1","mDNS",12345,LanServiceTransport::udp}},"actual same-responder typed declarations incorrect");
        require(lan_service_selected(declarations[1],"127.0.0.1",3399)&&!lan_service_selected(declarations[1],"127.0.0.2",3399)&&!lan_service_selected(declarations[1],"127.0.0.1",3389),"exact declared port");
        require(lan_rdp_draft_allowed(declarations[1],"127.0.0.1",3399,false)&&!lan_rdp_draft_allowed(declarations[0],"127.0.0.1",8080,false)&&lan_rdp_draft_allowed({},"192.168.188.22",3390,true)&&!lan_rdp_draft_allowed({},"192.168.188.22",3399,true),"RDP declared vs user chosen unconfirmed");
        require(lan_rtsp_draft_allowed(declarations[2],"127.0.0.1",8559)&&!lan_rtsp_draft_allowed(declarations[2],"127.0.0.1",554)&&!lan_rtsp_draft_allowed(declarations[2],"127.0.0.2",8559)&&!lan_rtsp_draft_allowed(declarations[1],"127.0.0.1",3399),"actual declared RTSP exact nonstandard port, no guessed path/port");
        require(lan_telnet_draft_allowed(declarations[5],"127.0.0.1",2327)&&!lan_telnet_draft_allowed(declarations[5],"127.0.0.1",23)&&!lan_telnet_draft_allowed(declarations[5],"127.0.0.2",2327)&&!lan_telnet_draft_allowed(declarations[8],"127.0.0.1",1161),"exact declared Telnet only");
        require(lan_ssh_draft_allowed(declarations[4],"127.0.0.1",2222)&&!lan_ssh_draft_allowed(declarations[4],"127.0.0.2",2222)&&!lan_ssh_draft_allowed(declarations[4],"127.0.0.1",22)&&!lan_ssh_draft_allowed(declarations[1],"127.0.0.1",3399),"SSH exact declared nonstandard port, no inference from RDP");
        require(lan_vnc_draft_allowed(declarations[6],"127.0.0.1",5907)&&lan_vnc_draft_allowed(declarations[7],"127.0.0.1",5911)&&!lan_vnc_draft_allowed(declarations[6],"127.0.0.1",5900)&&!lan_vnc_draft_allowed(declarations[6],"127.0.0.2",5907)&&!lan_vnc_draft_allowed(declarations[4],"127.0.0.1",2222),"actual RFB/VNC aliases exact distinct ports; no guessed 5900 or foreign host/protocol");
        require(lan_snmp_draft_allowed(declarations[3],"127.0.0.1",1161)&&!lan_snmp_draft_allowed(declarations[3],"127.0.0.2",1161)&&!lan_snmp_draft_allowed(declarations[3],"127.0.0.1",161)&&!lan_snmp_draft_allowed(declarations[8],"127.0.0.1",1161)&&!lan_tcp_draft_allowed(declarations[3],"127.0.0.1",1161)&&lan_tcp_draft_allowed(declarations[9],"127.0.0.1",12345)&&!lan_tcp_draft_allowed(declarations[10],"127.0.0.1",12345),"SNMP UDP only, generic same-port UDP not TCP, _snmp._tcp generic");
        for(auto protocol:{"SSH","VNC","RDP","HTTP","HTTPS","RTSP","Telnet"}){LanServiceDeclaration fake{"127.0.0.1",protocol,1161,LanServiceTransport::udp};require(!lan_telnet_draft_allowed(fake,"127.0.0.1",1161)&&!lan_ssh_draft_allowed(fake,"127.0.0.1",1161)&&!lan_vnc_draft_allowed(fake,"127.0.0.1",1161)&&!lan_rtsp_draft_allowed(fake,"127.0.0.1",1161)&&!lan_rdp_draft_allowed(fake,"127.0.0.1",1161,false)&&!lan_device_web_allowed(fake,"127.0.0.1",1161,false,false)&&!lan_device_web_allowed(fake,"127.0.0.1",1161,true,false),"UDP cannot authorize a TCP client");}
        require(!lan_tcp_draft_allowed({"127.0.0.1","mDNS",1161},"127.0.0.1",1161)&&!lan_snmp_draft_allowed({"127.0.0.1","SNMP",5353,LanServiceTransport::udp},"127.0.0.1",5353),"unknown transport and mDNS port cannot authorize clients");
        std::cout<<"PASS actual declared Telnet TCP 2327, RTSP TCP 8559, SNMP UDP 1161, _snmp._tcp generic TCP, distinct generic same-port TCP/UDP 12345, no UDP/unknown TCP actions\n";
        require(lan_rdp_owner_current(true,true,true,true,1000,1000)&&!lan_rdp_owner_current(false,true,true,true,1000,999)&&!lan_rdp_owner_current(true,false,true,true,1000,999)&&!lan_rdp_owner_current(true,true,false,true,1000,999)&&!lan_rdp_owner_current(true,true,true,false,1000,999)&&!lan_rdp_owner_current(true,true,true,true,1,1)&&!lan_rdp_owner_current(true,true,true,true,1000,1001),"guided RDP scope, consent ticket, expiry, revoked sentinel");
        require(lan_guided_start_available(false,true,true)&&!lan_guided_start_available(true,true,true)&&!lan_guided_start_available(false,false,true)&&!lan_guided_start_available(false,true,false),"one explicit guided start only even if native returns Ready");
        auto invalid_type=found;for(auto& x:invalid_type.services)x.service.type={"_snmp","_udp","example"};require(lan_service_declarations(invalid_type,{},nullptr).empty(),"non-local service type cannot authorize transport");
        for(auto& x:invalid_type.services)x.service.type={"notservice","_tcp","local"};require(lan_service_declarations(invalid_type,{},nullptr).empty(),"invalid DNS-SD service type cannot authorize TCP");
        auto foreign=found;for(auto& x:foreign.services)x.service.ipv4={"192.168.188.22"};require(lan_service_declarations(foreign,{},nullptr).empty(),"foreign advertised A becomes a responder endpoint");
        LanScope no_scope{"wrong","192.168.188.13",24,1};no_scope.guid="{owned}";no_scope.hardware=true;require(lan_service_declarations(found,{},&no_scope).empty(),"foreign scope accepted");
        unsigned owner_checks=0;bool revoked=false;try{(void)mdns_loopback_fixture(port,{},[&]{if(++owner_checks<3)return true;const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);while(!std::filesystem::exists(argv[2])&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(20));if(!std::filesystem::exists(argv[2]))throw std::runtime_error("owned first datagram receipt missing");return false;});}catch(...){revoked=true;}require(revoked&&owner_checks==3&&std::filesystem::exists(argv[2]),"owner revocation before next datagram failed");
        std::cout<<"PASS typed actual mDNS same-responder ports, foreign/unknown scope denied, owner revoked before next UDP send\n";
        std::stop_source stop;stop.request_stop();bool cancelled=false;try{mdns_loopback_fixture(port,stop.get_token());}catch(const std::exception&){cancelled=true;}require(cancelled,"cancel ignored");
        std::cout<<"PASS native UDP DNS-SD legacy query, meta discovery follow-up, actual PTR/SRV/A, wrong ID/source refusal, off-scope filter and cancellation\n";return 0;
    }catch(const std::exception& e){std::cerr<<"mDNS fixture failure: "<<e.what()<<"\n";return 1;}
}
