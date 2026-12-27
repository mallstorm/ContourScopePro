#include "contour/wifi_survey.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
using namespace contour;
using B=std::vector<std::uint8_t>;
void ie(B& dst,unsigned kind,const B& payload){dst.push_back(static_cast<std::uint8_t>(kind));dst.push_back(static_cast<std::uint8_t>(payload.size()));dst.insert(dst.end(),payload.begin(),payload.end());}
B rsn(std::initializer_list<unsigned> akms){
    B b{1,0,0,15,172,4,1,0,0,15,172,4,static_cast<uint8_t>(akms.size()),0};
    for(auto k:akms)b.insert(b.end(),{0,15,172,static_cast<std::uint8_t>(k)});
    return b;
}
int main(){unsigned n=0;try{
    auto require=[&](bool good,const char* why){++n;if(!good)throw std::runtime_error(why);};
    require(wifi_channel(2412).channel==1&&wifi_channel(2472).channel==13&&wifi_channel(2484).channel==14,"2.4 GHz");
    require(wifi_channel(5180).channel==36&&wifi_channel(5825).channel==165&&wifi_channel(5181).band==0,"5 GHz");
    require(wifi_channel(5935).channel==2&&wifi_channel(5955).channel==1&&wifi_channel(7115).channel==233,"6 GHz");
    require(wifi_channel(58320).channel==1&&wifi_channel(69120).channel==6,"60 GHz");
    require(wifi_channel(1).band==0&&wifi_channel(5500).channel==100,"unknown frequency");
    require(wifi_phy_name(10).find("6/6E")!=std::string::npos&&wifi_phy_name(0)=="Не определено","PHY mapping");
    require(wifi_ssid(B{})=="Скрытая сеть"&&wifi_ssid(B{'A','P'})=="AP","SSID bytes");
    require(wifi_ssid(B{0xd0,0x95,0xd0,0xb2,0xd0,0xb0})=="Ева","SSID UTF-8");
    require(wifi_ssid(B{0xc0,0x80})=="SSID HEX C080"&&wifi_ssid(B{65,0,66})=="SSID HEX 410042","unsafe SSID escaped");
    require(wifi_ssid(B{0xe2,0x80,0xae})=="SSID HEX E280AE","bidi escaped");
    require(wifi_bssid(B{2,0,1,2,3,255})=="02:00:01:02:03:FF"&&wifi_bssid(B{0,0,0,0,0,0}).empty(),"BSSID");
    require(wifi_information(2412,false,{}).open,"real privacy bit off");
    require(wifi_information(2412,true,{}).legacy_privacy&&!wifi_information(2412,true,{}).open,"legacy not definite WEP");
    B info;ie(info,48,rsn({2,8}));auto x=wifi_information(5180,true,info);require(x.security=="WPA2/WPA3"&&!x.open,"WPA transition");
    info.clear();ie(info,48,rsn({18}));require(wifi_information(5955,true,info).security.find("OWE")==0,"OWE encryption");
    info.clear();ie(info,48,rsn({1}));require(wifi_information(5180,true,info).security.find("Enterprise")!=std::string::npos,"802.1X");
    info.clear();ie(info,48,B{1,0});x=wifi_information(5180,false,info);require(x.malformed&&!x.open,"broken RSN not open");
    info={48,20,0};x=wifi_information(5180,false,info);require(x.malformed&&!x.open,"truncated IE");
    info.clear();ie(info,61,{6,5});x=wifi_information(2437,true,info);require(x.intervals.size()==1&&x.intervals[0].center==2447&&x.intervals[0].width==40,"HT40 upper");
    info.clear();ie(info,61,{36,0});ie(info,192,{1,42,0});x=wifi_information(5180,true,info);require(x.intervals.size()==1&&x.intervals[0].center==5210&&x.intervals[0].width==80,"VHT80 center");
    info.clear();ie(info,192,{1,42,50});x=wifi_information(5180,true,info);require(x.intervals.size()==1&&x.intervals[0].center==5250&&x.intervals[0].width==160,"VHT160 signaling");
    info.clear();ie(info,192,{1,42,155});x=wifi_information(5180,true,info);require(x.intervals.size()==2&&x.intervals[1].center==5775,"VHT80+80");
    info.clear();ie(info,192,{1,155,0});require(wifi_information(5180,false,info).intervals.empty(),"reject inconsistent width");
    require(wifi_information(5955,true,{}).intervals.empty(),"no invented HE width");
    WifiNetwork a{},b{};a.adapter_id=b.adapter_id="same";a.bssid="A";b.bssid="B";a.channel=b.channel={1,24};a.info.intervals={{2412,20}};b.info.intervals={{2427,20}};
    require(wifi_overlaps(a,b),"overlapping 20 MHz");b.info.intervals={{2432,20}};require(!wifi_overlaps(a,b),"touching not overlapping");b.info.intervals.clear();require(!wifi_overlaps(a,b),"unknown width no false overlap");
    b.info.intervals={{2412,20}};b.adapter_id="other";require(!wifi_overlaps(a,b),"different adapters not duplicated");
    for(unsigned nseed=0;nseed<4096;++nseed){B malformed;unsigned rnd=nseed+1;for(unsigned i=0;i<nseed%128;++i){rnd=rnd*1664525+1013904223;malformed.push_back(static_cast<uint8_t>(rnd>>20));}auto result=wifi_information(5180,true,malformed);(void)result;}
    std::cout<<n<<" Wi-Fi survey checks and 4096 malformed IE samples passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
