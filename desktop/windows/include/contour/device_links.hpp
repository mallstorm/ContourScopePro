#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <optional>
namespace contour {
struct DeviceUrl {
    std::string scheme,host,target;
    unsigned short port=0;
    bool secure()const{return scheme=="https";}
    std::string origin()const;
    std::string string()const;
};
DeviceUrl local_device_url(std::string_view text);
DeviceUrl related_device_url(const DeviceUrl& base,std::string_view reference);
bool local_device_ipv4(std::string_view host);
bool content_directory_service(std::string_view type);
std::string dlna_browse_xml(std::string_view service,std::string_view id,unsigned start,unsigned count);
struct SsdpAnnouncement {DeviceUrl location;std::string server,st,usn;};
std::optional<SsdpAnnouncement> parse_ssdp_response(std::string_view packet,std::string_view sender);
// Separate exact InternetGatewayDevice search; legacy DLNA acceptance unchanged.
bool igd_device_type(std::string_view type)noexcept;
std::optional<SsdpAnnouncement> parse_ssdp_igd_response(std::string_view packet,std::string_view sender);
}
