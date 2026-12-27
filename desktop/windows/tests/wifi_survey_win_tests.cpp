#include "contour/wifi_survey.hpp"
#include "../src/optional_wlan_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){
    try{
        OptionalWlanApi missing(false);HANDLE absent=reinterpret_cast<HANDLE>(1);DWORD version=0;if(missing.available()||missing.open_handle(2,&version,&absent)!=ERROR_MOD_NOT_FOUND||absent)throw std::runtime_error("Missing optional WLAN must not fabricate a handle");
        std::stop_source stop;stop.request_stop();if(!wifi_snapshot(true,stop.get_token()).cancelled)throw std::runtime_error("pre-cancel");
        auto bad=wifi_signal("not-a-guid");if(bad.rssi||bad.quality||bad.detail.empty())throw std::runtime_error("invalid adapter fabricated");
        auto list=wifi_snapshot(false,{});
        if(list.adapters.empty()&&list.notes.empty())throw std::runtime_error("empty WLAN must report unavailability");
        if(list.fresh_scan)throw std::runtime_error("cached list mislabeled as active scan");
        for(const auto& a:list.adapters){if(a.id.empty())throw std::runtime_error("missing adapter identity");if(!a.connected_bssid.empty()){auto signal=wifi_signal(a.id);if(signal.rssi&&(*signal.rssi<-127||*signal.rssi>-1))throw std::runtime_error("invalid RSSI");}}
        for(const auto& n:list.networks){if(n.bssid.empty()||n.quality>100||n.quality< -1||n.rssi>0||n.rssi< -127)throw std::runtime_error("invalid BSS observation");}
        std::cout<<"PASS native WLAN API; adapters "<<list.adapters.size()<<", BSS "<<list.networks.size()<<"; physical scan/signal require Wi-Fi hardware\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
