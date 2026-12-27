#pragma once
#include "contour/device_links.hpp"
#include "contour/lan_plan.hpp"
#include <stop_token>
#include <vector>
namespace contour {
struct DlnaDevice {DeviceUrl description,control;std::string name,manufacturer,model,service;};
struct DlnaItem {std::string id,title,mime;bool container=false;std::optional<DeviceUrl> media;};
struct DlnaPage {std::vector<DlnaItem> items;unsigned start=0,number_returned=0,total_matches=0;bool has_more=false;};
DlnaDevice dlna_parse_description(const DeviceUrl&,std::string_view xml);
DlnaPage dlna_parse_browse(const DlnaDevice&,std::string_view xml,unsigned start,unsigned requested);
DlnaDevice dlna_describe(const DeviceUrl&,std::stop_token={});
DlnaPage dlna_browse(const DlnaDevice&,std::string_view id,unsigned start,std::stop_token={});
std::vector<SsdpAnnouncement> discover_dlna(const LanScope&,std::stop_token={});
std::vector<SsdpAnnouncement> ssdp_loopback_fixture(unsigned short port,std::stop_token={});
}
