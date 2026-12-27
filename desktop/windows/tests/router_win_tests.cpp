#include "contour/router_win.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
 if(argc!=3&&argc!=4)return 2;auto port=std::stoi(argv[1]);if(port<1||port>65535)return 2;
 const std::string mode=argv[2],user="fixture-user",password="fixture-password",token="1234567890abcdef1234567890abcdef";
 auto kind=mode=="openwrt"||mode=="openwrt-fallback"||mode=="wrong-id"?RouterKind::openwrt:RouterKind::routeros;
 auto endpoint=router_endpoint(kind,"https://127.0.0.1:"+std::to_string(port));
 std::stop_source stop;if(mode=="cancel")stop.request_stop();std::string pem;if(argc==4)pem=read_router_ca_file(std::filesystem::path(argv[3]));auto r=diagnose_router(endpoint,user,password,stop.get_token(),pem);
 auto has=[&](const std::string& v){return std::any_of(r.facts.begin(),r.facts.end(),[&](const auto& f){return f.detail.find(v)!=std::string::npos;});};
 if(has(user)||has(password)||has(token))throw std::runtime_error("credential/token escaped projection");
 if(mode=="routeros"||mode=="custom-ca"){if(r.state!=TaskState::completed||r.result!="router_read"||!has("Owned RouterOS")||!has("AA:BB:CC:DD:EE:FF"))throw std::runtime_error("RouterOS native HTTPS observation missing");}
 else if(mode=="partial"){if(r.state!=TaskState::completed||r.result!="router_partial"||!has("Owned RouterOS"))throw std::runtime_error("Read-only ACL must produce partial snapshot");}
 else if(mode=="openwrt"||mode=="openwrt-fallback"){if(r.state!=TaskState::completed||r.result!="router_read"||!has("Owned OpenWrt")||!has(mode=="openwrt"?"LuCI":"odhcpd"))throw std::runtime_error("OpenWrt native HTTPS observation missing");}
 else if(mode=="cancel"){if(r.state!=TaskState::cancelled)throw std::runtime_error("Cancellation not observed");}
 else if(r.state!=TaskState::failed)throw std::runtime_error("Router failure incorrectly accepted");
 std::cout<<"PASS native router "<<mode<<" "<<r.result<<"\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL router fixture: "<<e.what()<<"\n";return 1;}}
