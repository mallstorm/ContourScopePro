#include "contour/gateway.hpp"
#include "contour/subscription.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace contour;
int main(int argc,char** argv){try{
 auto need=[](bool yes,const char* why){if(!yes)throw std::runtime_error(why);};
 const std::vector<std::pair<std::string,std::string>> fixtures={
  {"tuic","tuic://12345678-1234-1234-1234-123456789abc:fixture-secret@127.0.0.1:443?sni=localhost&congestion_control=bbr&udp_relay_mode=native&allowInsecure=0"},
  {"anytls","anytls://fixture-secret@127.0.0.1:443?sni=localhost&insecure=0&fp=chrome"},
  {"socks4","socks4://fixture-user@127.0.0.1:1080"},
  {"socks4a","socks4a://fixture-user:@127.0.0.1:1080"}
 };
 for(const auto& [name,uri]:fixtures){
  auto p=GatewayProfile::parse(uri);need(p.requires_singbox(),"alternate profile");
  auto q=GatewayProfile::parse(pinned_source_uri(p,"1.1.1.1"));need(q.singbox==p.singbox&&q.host=="1.1.1.1","pin preserves sing-box options");
  auto cfg=singbox_config({{p,12345,"contour","synthetic-password",GatewayIngress::socks5}});
  need(cfg["inbounds"][0]["listen"]=="127.0.0.1"&&cfg["inbounds"][0]["users"][0]["username"]=="contour"&&cfg["route"]["final"]=="deny","local authentication and fail closed");
  need(cfg["outbounds"][1]["type"]==(name.starts_with("socks")?"socks":name),"correct backend type");
  if(name.starts_with("socks"))need(p.singbox_tcp_only()&&cfg["route"]["rules"][0]["action"]=="reject","SOCKS4 UDP explicitly denied");
  if(argc==3&&std::string(argv[1])=="--emit"){std::filesystem::create_directories(argv[2]);std::ofstream out(std::filesystem::path(argv[2])/(name+".json"));out<<cfg.dump();if(!out)throw std::runtime_error("fixture write");}
 }
 for(const char* uri:{"tuic://bad:password@example.com:443","tuic://12345678-1234-1234-1234-123456789abc:secret@example.com:443?allowInsecure=1","tuic://12345678-1234-1234-1234-123456789abc:secret@example.com:443?zero_rtt_handshake=1","anytls://secret@example.com:443?insecure=1","socks4://user:password@example.com:1080","socks4a://example.com:1080?udp=1"}){bool rejected=false;try{(void)GatewayProfile::parse(uri);}catch(...){rejected=true;}need(rejected,"unsafe or unsupported option rejected");}
 auto first=GatewayProfile::parse(fixtures[0].second),second=GatewayProfile::parse(fixtures[1].second);
 auto multi=singbox_config({{first,12345,"user-a","synthetic-password",GatewayIngress::socks5},{second,12346,"user-b","synthetic-password",GatewayIngress::socks5}});
 need(multi["inbounds"].size()==2&&multi["route"]["rules"].size()==2,"distinct local inbounds per bridge");
 std::cout<<"PASS sing-box profiles, pinning, local authentication and fail closed config\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
