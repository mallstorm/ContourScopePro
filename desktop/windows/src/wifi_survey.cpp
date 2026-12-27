#include "contour/wifi_survey.hpp"
#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace contour {
WifiChannel wifi_channel(int mhz){
    if(mhz==2484)return {14,24};
    if(mhz>=2412&&mhz<=2472&&(mhz-2412)%5==0)return {(mhz-2407)/5,24};
    if(mhz>=4910&&mhz<=4980&&(mhz-4000)%5==0)return {(mhz-4000)/5,5};
    if(mhz>=5005&&mhz<=5895&&(mhz-5000)%5==0)return {(mhz-5000)/5,5};
    if(mhz==5935)return {2,6};
    if(mhz>=5955&&mhz<=7115&&(mhz-5950)%5==0)return {(mhz-5950)/5,6};
    if(mhz>=58320&&mhz<=69120&&(mhz-56160)%2160==0)return {(mhz-56160)/2160,60};
    return {};
}
std::string wifi_band_name(int band){switch(band){case 24:return "2,4 ГГц";case 5:return "5 ГГц";case 6:return "6 ГГц";case 60:return "60 ГГц";default:return "Диапазон неизвестен";}}
std::string wifi_phy_name(unsigned v){
    switch(v){case 1:return "FHSS";case 2:return "DSSS";case 3:return "802.11 IR";case 4:return "802.11a";case 5:return "802.11b";case 6:return "802.11g";case 7:return "Wi-Fi 4 (n)";case 8:return "Wi-Fi 5 (ac)";case 9:return "802.11ad";case 10:return "Wi-Fi 6/6E (ax)";case 11:return "Wi-Fi 7 (be)";default:return "Не определено";}
}
namespace {
std::string hex(std::span<const std::uint8_t> b,bool colons){static constexpr char digits[]="0123456789ABCDEF";std::string out;
    for(auto v:b){if(colons&&!out.empty())out+=':';out+=digits[v>>4];out+=digits[v&15];}return out;}
bool safe_utf8(std::span<const std::uint8_t> b){
    for(std::size_t i=0;i<b.size();){auto x=b[i++];std::uint32_t c=x;unsigned n=0;
        if(x>=0x80){if(x>=0xc2&&x<=0xdf){c=x&31;n=1;}else if(x>=0xe0&&x<=0xef){c=x&15;n=2;}else if(x>=0xf0&&x<=0xf4){c=x&7;n=3;}else return false;
            if(n>b.size()-i)return false;
            for(unsigned j=0;j<n;++j){auto z=b[i++];if((z&0xc0)!=0x80)return false;c=(c<<6)|(z&63);}
            if((n==2&&c<0x800)||(n==3&&c<0x10000)||c>0x10ffff||(c>=0xd800&&c<=0xdfff))return false;
        }
        if(c<32||(c>=0x7f&&c<=0x9f)||(c>=0x202a&&c<=0x202e)||(c>=0x2066&&c<=0x2069)||c==0xfeff)return false;
    }return true;
}
using Bytes=std::span<const std::uint8_t>;
unsigned le16(Bytes a,std::size_t p){return unsigned(a[p])|(unsigned(a[p+1])<<8);}
bool oui(Bytes a,std::size_t p,bool rsn){
    return a[p]==0&&(rsn?a[p+1]==0x0f&&a[p+2]==0xac:a[p+1]==0x50&&a[p+2]==0xf2);
}
struct Akm {bool valid=false,psk=false,enterprise=false,sae=false,owe=false,unknown=false;};
Akm akm(Bytes a,bool rsn){
    Akm k;if(a.size()<18||le16(a,0)!=1)return k;std::size_t pos=6;
    auto pc=le16(a,pos);pos+=2;if(!pc||pc>(a.size()-pos)/4)return k;
    pos+=4*pc;if(a.size()-pos<2)return k;
    auto count=le16(a,pos);pos+=2;if(!count||count>(a.size()-pos)/4)return k;
    for(unsigned i=0;i<count;++i,pos+=4){
        if(!oui(a,pos,rsn)){k.unknown=true;continue;}
        auto t=a[pos+3];
        if(rsn&&(t==8||t==9||t==24||t==25)){k.sae=true;continue;}
        if(rsn&&t==18){k.owe=true;continue;}
        if(t==2||(rsn&&(t==4||t==6||t==19||t==20))){k.psk=true;continue;}
        if(t==1||(rsn&&(t==3||t==5||t==11||t==12||t==13||t==14||t==15||t==16||t==17))){k.enterprise=true;continue;}
        k.unknown=true;
    }
    k.valid=true;return k;
}
int center_for(int channel,int band){if(channel<=0)return 0;if(band==24)return channel==14?2484:2407+5*channel;
    if(band==5)return 5000+5*channel;
    if(band==6)return channel==2?5935:5950+5*channel;return 0;}
bool valid_interval(WifiInterval x,int band,int primary){
    if(x.width!=20&&x.width!=40&&x.width!=80&&x.width!=160&&x.width!=320)return false;
    if(!x.center||wifi_channel(x.center).band!=band||std::abs(x.center-primary)>x.width/2-10)return false;
    return true;
}
}
std::string wifi_ssid(std::span<const std::uint8_t> b){if(b.empty())return "Скрытая сеть";
    if(b.size()>32)b=b.first(32);
    return safe_utf8(b)?std::string(reinterpret_cast<const char*>(b.data()),b.size()):"SSID HEX "+hex(b,false);}
std::string wifi_bssid(std::span<const std::uint8_t> b){if(b.size()!=6||(b[0]&1)||std::all_of(b.begin(),b.end(),[](auto x){return x==0;}))return "";return hex(b,true);}
WifiInformation wifi_information(int mhz,bool privacy,std::span<const std::uint8_t> ies){
    WifiInformation r;Akm rsn,wpa;bool found_rsn=false,found_wpa=false;
    std::optional<WifiInterval> ht;
    std::optional<std::vector<WifiInterval>> vht;
    auto ch=wifi_channel(mhz);
    for(std::size_t n=0;n<ies.size();){
        if(ies.size()-n<2){r.malformed=true;break;}
        unsigned type=ies[n],len=ies[n+1];n+=2;if(len>ies.size()-n){r.malformed=true;break;}
        Bytes a=ies.subspan(n,len);n+=len;
        if(type==48){found_rsn=true;rsn=akm(a,true);if(!rsn.valid)r.malformed=true;}
        else if(type==221&&a.size()>=4&&oui(a,0,false)&&a[3]==1){found_wpa=true;wpa=akm(a.subspan(4),false);if(!wpa.valid)r.malformed=true;}
        else if(type==61&&a.size()>=2&&(ch.band==24||ch.band==5)){
            if(a[0]!=ch.channel)continue;
            auto offset=a[1]&3;auto wide=(a[1]&4)!=0;
            WifiInterval interval{mhz,20};
            if(wide&&(offset==1||offset==3))interval={mhz+(offset==1?10:-10),40};
            if(valid_interval(interval,ch.band,mhz))ht=interval;
        }
        else if(type==192&&a.size()>=3&&ch.band==5&&a[0]){
            int c0=center_for(a[1],5),c1=center_for(a[2],5),diff=std::abs(int(a[1])-int(a[2]));
            std::vector<WifiInterval> w;
            if(a[0]==1){
                if(!a[2])w={{c0,80}};
                else if(diff==8)w={{c1,160}};
                else if(diff>16)w={{c0,80},{c1,80}};
            }else if(a[0]==2)w={{c0,160}};
            else if(a[0]==3&&diff>16)w={{c0,80},{c1,80}};
            if(!w.empty()&&valid_interval(w[0],5,mhz)&&(w.size()==1||(c1&&wifi_channel(c1).band==5)))vht=w;
        }
    }
    if(found_rsn&&rsn.valid){
        r.security=rsn.sae?(rsn.psk?"WPA2/WPA3":"WPA3 (SAE)"):rsn.owe?"OWE (шифрование без пароля)":rsn.enterprise?"WPA2/3 Enterprise":rsn.psk?"WPA2 (PSK)":"RSN, AKM неизвестен";
        if(found_wpa&&wpa.valid)r.security+=" + WPA";
    }else if(found_wpa&&wpa.valid)r.security=wpa.enterprise?"WPA Enterprise":wpa.psk?"WPA (PSK)":"WPA, AKM неизвестен";
    else if(found_rsn||found_wpa||r.malformed)r.security="Не определено: неполные IE";
    else if(privacy){r.security="Privacy (возможен WEP; не подтверждён)";r.legacy_privacy=true;}
    else{r.security="Открытая сеть";r.open=true;}
    if(!r.malformed){
        if(vht)r.intervals=*vht;else if(ht)r.intervals={*ht};
        // No HE/EHT operation guess: Windows BSS list may not expose the
        // 6 GHz width; leave it unmeasured, rather than inventing 20 MHz.
    }
    return r;
}
bool wifi_overlaps(const WifiNetwork& a,const WifiNetwork& b){
    if(a.bssid.empty()||b.bssid.empty()||a.bssid==b.bssid||a.adapter_id!=b.adapter_id||!a.channel.band||a.channel.band!=b.channel.band)return false;
    for(auto x:a.info.intervals)for(auto y:b.info.intervals){
        if(std::max(2*x.center-x.width,2*y.center-y.width)<std::min(2*x.center+x.width,2*y.center+y.width))return true;
    }return false;
}
}
