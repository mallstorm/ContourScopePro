#pragma once
#include "contour/device_links.hpp"
#include <map>
#include <memory>
#include <stop_token>
#include <vector>
#include <functional>
namespace contour {
class NativeCameraPlayer;
struct OnvifProfile {std::string token,name;};
struct OnvifDevice {
    DeviceUrl base,media;std::string media_ns;std::map<std::string,std::string> info;std::vector<OnvifProfile> profiles;std::string network;
};
std::string camera_rtsp_uri(const DeviceUrl& base,std::string_view advertised);
DeviceUrl camera_related_http(const DeviceUrl& base,std::string_view advertised);
class OnvifClient {
    DeviceUrl base_;std::string user_,password_;
public:
    OnvifClient(DeviceUrl,std::string user,std::string password);
    ~OnvifClient();
    OnvifClient(const OnvifClient&)=delete;
    OnvifDevice inspect(std::stop_token={})const;
    std::string stream_uri(const OnvifDevice&,std::string_view token,std::stop_token={})const;
    void play(NativeCameraPlayer&,const OnvifDevice&,std::string_view uri,std::function<void()> notify)const;
};
}
