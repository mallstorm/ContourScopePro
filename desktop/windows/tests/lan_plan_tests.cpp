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
    home.guid="{fixture-a}";const auto key=lan_scope_receipt_key(home);const std::string one(64,'a'),two(64,'b');LanScopeReceipt ok_scope{key,one};auto other=home;other.guid="{fixture-b}";auto prefix=home;prefix.prefix=25;auto source=home;source.source="192.168.12.14";
    ok(current_lan_receipt(ok_scope,ok_scope,true,false)&&!current_lan_receipt(ok_scope,{lan_scope_receipt_key(other),one},true,false)&&!current_lan_receipt(ok_scope,{lan_scope_receipt_key(prefix),one},true,false)&&!current_lan_receipt(ok_scope,{lan_scope_receipt_key(source),one},true,false)&&!current_lan_receipt(ok_scope,{key,two},true,false)&&!current_lan_receipt(ok_scope,ok_scope,false,false)&&!current_lan_receipt(ok_scope,ok_scope,true,true),"exact GUID/prefix/source/profile and A-B-A observed drift guards");
    ok(!lan_observed_drift_requires_stop(false,false,true,false)&&!lan_observed_drift_requires_stop(true,true,true,false)&&lan_observed_drift_requires_stop(true,false,true,false)&&lan_observed_drift_requires_stop(false,false,false,false)&&lan_observed_drift_requires_stop(false,false,true,true),"unknown NLM alone preserves explicit scoped operation; exact observed drift cancels");std::stop_source active_scan;if(lan_observed_drift_requires_stop(true,false,true,false))active_scan.request_stop();ok(active_scan.get_token().stop_requested(),"active scoped worker stop token on observed drift");
    auto material=network_receipt_material(one,"session-a",5,7);ok(!material.empty()&&material!=network_receipt_material(one,"session-a",5,8)&&material!=network_receipt_material(one,"session-a",6,7)&&material!=network_receipt_material(one,"session-b",5,7)&&network_receipt_material("bad","session-a",5,7).empty(),"receipt scope includes session/route epoch/observed generation");
    ok(hosts.size()==253&&hosts.front()=="192.168.12.1"&&hosts.back()=="192.168.12.254","bounded /24, own IP excluded");
    LanScope physical{"owned gateway","192.168.188.13",24,7};physical.guid="{owned-physical}";physical.hardware=true;auto exact=lan_scope_receipt_key(physical);
    ok(lan_gateway_address(physical,{{exact,"192.168.188.22",11},{exact,"192.168.188.1",30}})=="192.168.188.22","Actual nonstandard exact best gateway, not guessed .1");
    ok(!lan_gateway_address(physical,{{exact,"192.168.188.22",11},{exact,"192.168.188.1",11}})&&!lan_gateway_address(physical,{{exact,"0.0.0.0",1},{exact,"192.168.188.22",2}}),"Ambiguous or invalid preferred next hop not substituted");
    ok(!lan_gateway_address(physical,{{"other-interface","192.168.188.22",1}})&&!lan_gateway_address(physical,{{exact,"8.8.8.8",1}})&&!lan_gateway_address(physical,{{exact,"192.168.188.13",1}}),"Foreign/public/own gateway denied");
    auto virtual_scope=physical;virtual_scope.hardware=false;ok(!lan_gateway_address(virtual_scope,{{exact,"192.168.188.22",1}}),"Virtual interface no physical gateway proof");
    ok(lan_guided_target(physical,"192.168.188.22")&&!lan_guided_target(physical,"192.168.188.13")&&!lan_guided_target(physical,"127.0.0.1")&&!lan_guided_target(virtual_scope,"192.168.188.22"),"Exact bounded selected-device draft");
    auto broad=physical;broad.prefix=16;auto broad_key=lan_scope_receipt_key(broad);ok(lan_gateway_address(broad,{{broad_key,"192.168.1.22",1}})=="192.168.1.22"&&!lan_guided_target(broad,"192.168.1.22"),"Passive on-link original prefix remains separate from bounded /24 active checks");
    LanScope vethernet{"vEthernet Default Switch","172.20.32.1",24,4};LanScope wifi{"Wi-Fi","192.168.100.12",24,8};wifi.hardware=true;wifi.gateway=true;wifi.default_metric=25;wifi.egress=true;LanScope vpn{"Virtual tunnel","10.10.10.1",24,9};vpn.default_metric=1;vpn.egress=true;std::vector<LanScope> choices={vethernet,vpn,wifi};prioritize_lan_scopes(choices);ok(choices.front().interface_index==wifi.interface_index&&choices.back().interface_index==vethernet.interface_index,"prefer actual physical default Wi-Fi, retain explicit virtual choices");wifi.egress=false;choices={vethernet,vpn,wifi};prioritize_lan_scopes(choices);ok(choices.front().interface_index==wifi.interface_index,"physical default stays preferred under tunnel route");
    ok(lan_scope_contains(home,"192.168.12.1")&&!lan_scope_contains(home,"192.168.12.13")&&!lan_scope_contains(home,"192.168.12.0")&&!lan_scope_contains(home,"192.168.12.255")&&!lan_scope_contains(home,"192.168.13.1"),"on-link only");
    auto wide=home;wide.prefix=16;ok(lan_scan_subnet(wide).cidr()=="192.168.12.0/24"&&lan_scan_targets(wide).size()==253,"large networks deliberately clipped to local /24");
    LanScope narrow{"fixture","10.0.0.1",30,8};ok(lan_scan_targets(narrow)==std::vector<std::string>{"10.0.0.2"},"/30 peers");
    for(const auto& source:{"8.8.8.8","127.0.0.1","224.0.0.1","192.168.12.0","192.168.12.255"})reject([&]{lan_scan_targets({ "fixture",source,24,7});},"non-LAN or boundary rejected");
    reject([&]{lan_scan_targets({"fixture","192.168.12.13",31,7});},"point-to-point excluded");reject([&]{lan_scan_targets({"fixture","192.168.12.13",24,0});},"interface required");
    ok(parse_port_list("443, 80,22,8000-8002,80")==std::vector<unsigned short>({22,80,443,8000,8001,8002}),"bounded sorted dedup port list");
    for(const auto& raw:{"","0","65536","443-80","1-65","1,","1,,2","1-2-3","all","22 80"})reject([&]{parse_port_list(raw);},"unsafe/invalid port list");
    auto host=parse_exposure_target("Example.COM.");ok(host.host=="example.com"&&!host.literal,"one full DNS name");
    auto public_ip=parse_exposure_target("8.8.8.8");ok(public_ip.literal&&!public_ip.local_control,"explicit public literal");
    auto local=parse_exposure_target("127.0.0.1");ok(local.local_control&&exposure_addresses(local,{},2)==std::vector<std::string>{"127.0.0.1"},"explicit local control");
    ok(exposure_addresses(host,{"8.8.8.8","8.8.8.8","1.1.1.1"},16).size()==2,"DNS results canonical dedup");
    for(const auto* raw:{"","https://example.com","example.com:80","*.example.com","example..com","example.com..","/etc/hosts","192.168.1.1","169.254.169.254","AS123","10.0.0.1","127.0.0.2","1.2.3.4/24","localhost","abc.123"})reject([&]{parse_exposure_target(raw);},"invalid or unsafe exposure target");
    reject([&]{exposure_addresses(host,{"8.8.8.8","127.0.0.1"},1);},"mixed DNS private rejected before sockets");
    reject([&]{exposure_addresses(host,{"1.1.1.1","8.8.8.8"},33);},"bounded total");
    reject([&]{exposure_addresses(host,{"1.1.1.1","8.8.8.8","9.9.9.9","4.2.2.2","208.67.222.222"},1);},"bounded distinct DNS");
    reject([&]{exposure_addresses(public_ip,{"1.1.1.1"},1);},"literal no DNS override");
    std::cout<<"PASS private LAN scope, bounded /24 and explicit TCP port ranges\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL LAN "<<e.what()<<"\n";return 1;}}
