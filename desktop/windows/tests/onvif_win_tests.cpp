#include "contour/onvif_win.hpp"
#include <windows.h>
#include <objbase.h>
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool ok,const char* name){if(!ok)throw std::runtime_error(name);}
template<class F>void reject(F f,const char* why){bool ok=false;try{f();}catch(const std::exception&){ok=true;}require(ok,why);}
int main(int argc,char** argv){
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 2;struct Com{~Com(){CoUninitialize();}} com;
    try{
        if(argc!=4)return 2;std::string origin=argv[1],version=argv[2],mode=argv[3];auto base=local_device_url(origin+"/device");
        OnvifClient camera(base,"fixture-user","fixture-pass");
        if(mode=="reject"){reject([&]{camera.inspect();},"untrusted camera TLS accepted");std::cout<<"PASS untrusted ONVIF TLS rejected\n";return 0;}
        auto device=camera.inspect();bool v2=version=="media2";
        require(device.media_ns==(v2?"http://www.onvif.org/ver20/media/wsdl":"http://www.onvif.org/ver10/media/wsdl"),"media version");
        require(device.media.string()==origin+"/media"&&device.profiles.size()==2&&device.profiles[0].token=="p1"&&device.profiles[0].name=="Main","profiles exact");
        if(!v2)require(device.info.at("Manufacturer")=="Owned Camera"&&device.info.at("Model")=="CI","device information");else require(device.info.empty(),"unsupported info must remain empty");
        auto uri=camera.stream_uri(device,"p1");require(uri=="rtsp://127.0.0.1:8554/live?track=1","same host credential-free RTSP URI");
        reject([&]{camera.stream_uri(device,"unlisted");},"unknown profile accepted");
        reject([&]{camera_rtsp_uri(base,"rtsp://127.0.0.2/live");},"foreign RTSP accepted");
        reject([&]{camera_related_http(base,"http://127.0.0.2/media");},"foreign HTTP accepted");
        OnvifClient foreign(local_device_url(origin+"/foreign"),"fixture-user","fixture-pass");reject([&]{foreign.inspect();},"foreign announced Media URL followed");
        OnvifClient wrong(base,"fixture-user","wrong");reject([&]{wrong.inspect();},"incorrect password accepted");
        std::stop_source stop;stop.request_stop();reject([&]{camera.inspect(stop.get_token());},"cancelled camera request accepted");
        std::cout<<"PASS native ONVIF "<<version<<" UsernameToken, Digest, read-only SOAP and sanitized stream URI\n";return 0;
    }catch(const std::exception& e){std::cerr<<"ONVIF fixture failure: "<<e.what()<<"\n";return 1;}
}
