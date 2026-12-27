#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace contour {
struct WifiChannel {int channel=0;int band=0;}; // band: 24=2.4GHz, 5, 6, 60, 0 unknown
struct WifiInterval {int center=0,width=0;};
struct WifiInformation {
    std::string security="Не определено";
    bool open=false,legacy_privacy=false,malformed=false;
    std::vector<WifiInterval> intervals;
};
struct WifiNetwork {
    std::string adapter_id,ssid,bssid,phy;
    int mhz=0,rssi=0,quality=-1;
    std::int64_t age_seconds=-1;
    WifiChannel channel;
    WifiInformation info;
    bool connected=false;
};
struct WifiAdapter {
    std::string id,name,connected_ssid,connected_bssid,phy,security,detail;
    int quality=-1;
    std::uint64_t rx_bits=0,tx_bits=0;
};
struct WifiSnapshot {
    std::vector<WifiAdapter> adapters;
    std::vector<WifiNetwork> networks;
    std::vector<std::string> notes;
    bool fresh_scan=false,cancelled=false,access_denied=false;
};
struct WifiSignal {std::string adapter_id,bssid,ssid,detail;std::optional<int> rssi,quality;};
WifiChannel wifi_channel(int mhz);
std::string wifi_band_name(int band);
std::string wifi_phy_name(unsigned type);
std::string wifi_ssid(std::span<const std::uint8_t> bytes);
std::string wifi_bssid(std::span<const std::uint8_t> bytes);
WifiInformation wifi_information(int mhz,bool privacy,std::span<const std::uint8_t> information_elements);
bool wifi_overlaps(const WifiNetwork& a,const WifiNetwork& b);
#ifdef _WIN32
WifiSnapshot wifi_snapshot(bool request_scan,std::stop_token stop);
WifiSignal wifi_signal(std::string adapter_id);
#endif
}
