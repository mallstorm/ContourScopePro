#include "contour/gateway_device_win.hpp"
#include "contour/lan_services_win.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace contour;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void denied(F f,const char* why){bool failed=false;try{f();}catch(...){failed=true;}require(failed,why);}
unsigned short port(const char* x){auto n=std::stoi(x);if(n<1024||n>65535)throw std::runtime_error("fixture port");return static_cast<unsigned short>(n);}
int main(int argc,char** argv){
    try{
        if(argc==3&&std::string(argv[1])=="untrusted"){denied([&]{(void)gateway_web_loopback_fixture(port(argv[2]),true);},"removed fixture trust still accepted");std::cout<<"PASS removed exact fixture trust rejected\n";return 0;}
        if(argc==3&&std::string(argv[1])=="trusted"){auto web=gateway_web_loopback_fixture(port(argv[2]),true);require(web.scheme=="https"&&web.status==200&&web.openable()&&web.html&&!web.login,"actual standard trust HTTPS HTML not confirmed");std::cout<<"PASS actual strict standard-trust HTTPS numeric gateway response (owned loopback)\n";return 0;}
        if(argc==3&&std::string(argv[1])=="peer-trusted"){auto web=device_web_loopback_fixture("127.0.0.1",port(argv[2]),true);require(web.scheme=="https"&&web.status==200&&web.openable()&&web.html&&!web.login&&web.port==port(argv[2]),"actual nonstandard selected peer strict HTTPS not confirmed");std::cout<<"PASS selected peer exact nonstandard HTTPS root with standard trust (owned loopback)\n";return 0;}
        if(argc==3&&std::string(argv[1])=="peer-untrusted"){denied([&]{(void)device_web_loopback_fixture("127.0.0.1",port(argv[2]),true);},"removed peer fixture trust still accepted");std::cout<<"PASS selected peer removed trust rejected\n";return 0;}
        if(argc==8&&std::string(argv[1])=="peer"){
            auto http=port(argv[2]),redirect=port(argv[3]),tls=port(argv[4]),login=port(argv[5]),json=port(argv[6]),empty=port(argv[7]);
            LanServiceDeclaration web_decl{"127.0.0.1","HTTP",http,LanServiceTransport::tcp},ws_decl{"127.0.0.1","WS-Discovery HTTPS",tls,LanServiceTransport::tcp};
            require(lan_device_web_allowed(web_decl,"127.0.0.1",http,false,false)&&!lan_device_web_allowed(web_decl,"127.0.0.1",http,true,false)&&!lan_device_web_allowed(web_decl,"127.0.0.2",http,false,false)&&!lan_device_web_allowed(web_decl,"127.0.0.1",443,false,false)&&lan_device_web_allowed(ws_decl,"127.0.0.1",tls,false,false)&&lan_device_web_allowed(ws_decl,"127.0.0.1",tls,true,false)&&lan_device_web_allowed({},"192.168.188.22",80,false,true)&&lan_device_web_allowed({},"192.168.188.22",443,true,true)&&!lan_device_web_allowed({},"192.168.188.22",8080,false,true),"selected declaration exact peer/port/scheme and explicit manual standard only");
            auto web=device_web_loopback_fixture("127.0.0.1",http,false);require(web.scheme=="http"&&web.host=="127.0.0.1"&&web.port==http&&web.status==200&&web.html&&!web.login,"actual selected peer HTTP root absent");
            require(device_web_proof_matches(web,"127.0.0.1",http,false)&&!device_web_proof_matches(web,"127.0.0.2",http,false)&&!device_web_proof_matches(web,"127.0.0.1",443,false)&&!device_web_proof_matches(web,"127.0.0.1",http,true),"open receipt exact peer/port/scheme");
            auto r=device_web_loopback_fixture("127.0.0.1",redirect,false);require(r.status==302&&!r.openable(),"peer redirect openable");
            auto a=device_web_loopback_fixture("127.0.0.1",login,false);require(a.status==401&&a.login&&!a.html,"peer challenge lost");
            auto j=device_web_loopback_fixture("127.0.0.1",json,false);require(j.status==200&&!j.openable(),"peer JSON shown openable");
            auto e=device_web_loopback_fixture("127.0.0.1",empty,false);require(e.status==204&&!e.openable(),"peer empty shown openable");
            denied([&]{(void)device_web_loopback_fixture("127.0.0.1",tls,true);},"untrusted peer TLS accepted");
            denied([&]{(void)device_web_loopback_fixture("127.0.0.2",http,false);},"foreign peer accepted");
            denied([&]{(void)device_web_loopback_fixture("127.0.0.1",0,false);},"zero port accepted");
            denied([&]{(void)device_web_loopback_fixture("127.0.0.1",http,false,{},[]{return false;});},"revoked peer owner sent HTTP");
            std::stop_source stop;stop.request_stop();denied([&]{(void)device_web_loopback_fixture("127.0.0.1",http,false,stop.get_token());},"cancelled peer sent HTTP");
            LanScope wrong{"owned wrong scope","192.168.188.13",24,1};wrong.guid="{fixture}";wrong.hardware=true;
            denied([&]{(void)device_probe_web(wrong,"127.0.0.1",http,false,{},[]{return true;});},"production foreign peer accepted");
            denied([&]{(void)device_probe_web(wrong,"192.168.188.22",http,false,{},{});},"production missing owner accepted");
            std::cout<<"PASS actual selected peer exact nonstandard HTTP root, 401/302/JSON/204 distinct, foreign/owner/cancel/TLS denied\n";return 0;
        }
        if(argc!=9)throw std::runtime_error("owned fixture ports and receipt required");auto udp=port(argv[1]),http=port(argv[2]),redirect=port(argv[3]),tls=port(argv[4]),login=port(argv[5]),json=port(argv[6]),empty=port(argv[7]);
        require(gateway_open_sample_current(8,7,101,100,4601,true)&&!gateway_open_sample_current(7,7,101,100,101,true)&&!gateway_open_sample_current(8,7,99,100,101,true)&&!gateway_open_sample_current(8,7,101,100,4602,true)&&!gateway_open_sample_current(8,7,101,100,100,true)&&gateway_open_sample_current(8,7,10100,100,10100,true)&&!gateway_open_sample_current(8,7,10101,100,10101,true)&&!gateway_open_sample_current(8,7,101,100,101,false),"Open requires new after-consent fresh passive sample");
        const auto origin="http://127.0.0.1:"+std::to_string(http);
        auto found=gateway_igd_loopback_fixture(udp);require(found.size()==1&&found[0].type=="urn:schemas-upnp-org:device:InternetGatewayDevice:2"&&found[0].descriptor.string()==origin+"/igd.xml","actual exact IGD same-sender/dedup/foreign denial");
        auto identity=gateway_read_igd_loopback_fixture(found[0]);require(identity.name=="Owned gateway"&&identity.manufacturer=="Fixture manufacturer"&&identity.model=="Fixture 188.22"&&identity.type==found[0].type,"actual explicit descriptor identity mismatch");
        auto web=gateway_web_loopback_fixture(http,false);require(web.status==200&&web.html&&!web.login&&web.openable()&&web.host=="127.0.0.1"&&web.port==http,"actual owned HTTP HTML response not confirmed");
        auto red=gateway_web_loopback_fixture(redirect,false);require(red.status==302&&!red.openable(),"foreign redirect offered as openable");
        auto auth=gateway_web_loopback_fixture(login,false);require(auth.status==401&&auth.login&&!auth.html&&auth.openable(),"actual login challenge not distinguished");
        auto plain=gateway_web_loopback_fixture(json,false);require(plain.status==200&&!plain.openable(),"generic JSON shown as web page");
        auto no_content=gateway_web_loopback_fixture(empty,false);require(no_content.status==204&&!no_content.openable(),"empty response shown as web page");
        denied([&]{(void)gateway_web_loopback_fixture(tls,true);},"untrusted HTTPS accepted");
        denied([&]{(void)gateway_web_loopback_fixture(http,false,{},[]{return false;});},"revoked owner HTTP started");
        auto invalid=found[0];invalid.descriptor=local_device_url(origin+"/igd.xml?token=forbidden");denied([&]{(void)gateway_read_igd_loopback_fixture(invalid);},"query descriptor sent");
        invalid=found[0];invalid.descriptor=DeviceUrl{"http","127.0.0.2","/igd.xml",80};denied([&]{(void)gateway_read_igd_loopback_fixture(invalid);},"foreign descriptor sent");
        invalid=found[0];invalid.descriptor=local_device_url("http://127.0.0.1:"+std::to_string(redirect)+"/");denied([&]{(void)gateway_read_igd_loopback_fixture(invalid);},"redirect descriptor followed");
        denied([&]{(void)gateway_parse_igd_description("<root xmlns='urn:schemas-upnp-org:device-1-0'><device><deviceType>urn:schemas-upnp-org:device:MediaServer:1</deviceType></device></root>",found[0]);},"non-IGD model accepted");
        denied([&]{(void)gateway_parse_igd_description("<root xmlns='urn:schemas-upnp-org:device-1-0'><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:2</deviceType><modelName>A</modelName><modelName>B</modelName></device></root>",found[0]);},"ambiguous model accepted");
        LanScope wrong{"owned wrong scope","192.168.188.13",24,1};wrong.guid="{fixture}";wrong.hardware=true;
        denied([&]{(void)gateway_probe_web(wrong,"127.0.0.1",false,{},[]{return true;});},"production route accepted foreign gateway");
        unsigned checks=0;denied([&]{(void)gateway_igd_loopback_fixture(udp,{},[&]{if(++checks<3)return true;auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);while(!std::filesystem::exists(argv[8])&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(20));return false;});},"revoked SSDP sent more requests");
        require(checks==3&&std::filesystem::exists(argv[8]),"actual first owned datagram receipt before revocation missing");
        std::cout<<"PASS actual IGD exact SSDP v1/v2 same responder + explicit descriptor, self-announced identity only, HTTP/401/204/JSON distinctions, no foreign redirect/auth, untrusted TLS/foreign/query/owner denied\n";return 0;
    }catch(const std::exception& e){std::cerr<<"Gateway fixture failure: "<<e.what()<<"\n";return 1;}
}
