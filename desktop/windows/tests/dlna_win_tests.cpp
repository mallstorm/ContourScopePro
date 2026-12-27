#include "contour/dlna_win.hpp"
#include <windows.h>
#include <objbase.h>
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool v,const char* reason){if(!v)throw std::runtime_error(reason);}
template<class F>void reject(F f,const char* reason){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}require(rejected,reason);}
int main(int argc,char** argv){
    auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(init))return 2;struct Com{~Com(){CoUninitialize();}} com;
    try{
        if(argc!=5)return 2;auto address=std::string(argv[1]);auto udp=static_cast<unsigned short>(std::stoi(argv[2]));bool secure=std::string(argv[3])=="tls";bool cert_reject=std::string(argv[4])=="reject";
        auto root=local_device_url(address+"/desc.xml");
        if(cert_reject){reject([&]{dlna_describe(root);},"untrusted TLS accepted");std::cout<<"PASS untrusted DLNA TLS refused\n";return 0;}
        auto d=dlna_describe(root);
        require(d.name=="Owned Media"&&d.manufacturer=="Fixture"&&d.model=="Model A"&&d.service=="urn:schemas-upnp-org:service:ContentDirectory:2"&&d.control.string()==root.origin()+"/ctl","device description");
        auto first=dlna_browse(d,"0",0);require(first.items.size()==2&&first.total_matches==3&&first.has_more,"browse page 1");
        require(first.items[0].container&&first.items[0].id=="folder"&&first.items[0].title=="My & folder","container");
        require(!first.items[1].container&&first.items[1].media&&first.items[1].media->string()==root.origin()+"/media.mp4"&&first.items[1].mime=="video/mp4","safe media");
        auto second=dlna_browse(d,"0",2);require(second.items.size()==1&&!second.has_more&&!second.items[0].media,"foreign media refused");
        auto folder=dlna_browse(d,"folder",0);require(folder.items.empty()&&!folder.has_more,"empty folder");
        reject([&]{dlna_describe(local_device_url(address+"/redirect"));},"redirect accepted");
        reject([&]{dlna_describe(local_device_url(address+"/dtd"));},"DTD accepted");
        reject([&]{dlna_describe(local_device_url(address+"/foreign"));},"foreign control accepted");
        reject([&]{dlna_browse(d,"bad-count",0);},"inconsistent count accepted");
        if(!secure){auto found=ssdp_loopback_fixture(udp);require(found.size()==1&&found[0].location.string()==root.string(),"owned SSDP sender/dedup");}
        std::stop_source cancel;cancel.request_stop();reject([&]{dlna_describe(root,cancel.get_token());},"cancel ignored");
        std::cout<<"PASS native DLNA "<<(secure?"TLS":"HTTP + SSDP loopback")<<" description, paginated SOAP, foreign resource, redirect and DTD\n";return 0;
    }catch(const std::exception& e){std::cerr<<"DLNA fixture failure: "<<e.what()<<"\n";return 1;}
}
