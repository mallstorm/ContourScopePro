#pragma once
#include "contour/device_links.hpp"
#include <stop_token>
#include <string>
#include <string_view>
namespace contour {
struct DeviceHttpReply {unsigned status=0;std::string body,authenticate;};
DeviceHttpReply device_http(const DeviceUrl&,std::string_view method,std::string_view action,std::string_view body,std::stop_token,std::string_view auth={},std::size_t cap=2*1024*1024,bool soap12=false);
}
