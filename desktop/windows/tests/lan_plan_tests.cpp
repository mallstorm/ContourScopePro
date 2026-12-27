#include "contour/lan_plan.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace{
void ok(bool yes,const char* why){if(!yes)throw std::runtime_error(why);}
template<class F>void reject(F f,const char* why){bool denied=false;try{f();}catch(...){denied=true;}ok(denied,why);}
}
int main(){try{
    LanScope home{"fixture","192.168.12.13",24,7};auto hosts=lan_scan_targets(home);
    ok(hosts.size()==253&&hosts.front()=="192.168.12.1"&&hosts.back()=="192.168.12.254","bounded /24, own IP excluded");
    ok(lan_scope_contains(home,"192.168.12.1")&&!lan_scope_contains(home,"192.168.12.13")&&!lan_scope_contains(home,"192.168.12.0")&&!lan_scope_contains(home,"192.168.12.255")&&!lan_scope_contains(home,"192.168.13.1"),"on-link only");
    auto wide=home;wide.prefix=16;ok(lan_scan_subnet(wide).cidr()=="192.168.12.0/24"&&lan_scan_targets(wide).size()==253,"large networks deliberately clipped to local /24");
    LanScope narrow{"fixture","10.0.0.1",30,8};ok(lan_scan_targets(narrow)==std::vector<std::string>{"10.0.0.2"},"/30 peers");
    for(const auto& source:{"8.8.8.8","127.0.0.1","224.0.0.1","192.168.12.0","192.168.12.255"})reject([&]{lan_scan_targets({ "fixture",source,24,7});},"non-LAN or boundary rejected");
    reject([&]{lan_scan_targets({"fixture","192.168.12.13",31,7});},"point-to-point excluded");reject([&]{lan_scan_targets({"fixture","192.168.12.13",24,0});},"interface required");
    ok(parse_port_list("443, 80,22,8000-8002,80")==std::vector<unsigned short>({22,80,443,8000,8001,8002}),"bounded sorted dedup port list");
    for(const auto& raw:{"","0","65536","443-80","1-65","1,","1,,2","1-2-3","all","22 80"})reject([&]{parse_port_list(raw);},"unsafe/invalid port list");
    std::cout<<"PASS private LAN scope, bounded /24 and explicit TCP port ranges\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL LAN "<<e.what()<<"\n";return 1;}}
