#pragma once
#include <string>
#include <string_view>
namespace contour {
struct RdpEndpoint{std::string host;unsigned short port=3389;std::string username;unsigned width=1024,height=768;};
RdpEndpoint rdp_endpoint(std::string_view host,std::string_view port,std::string_view username,unsigned width,unsigned height);
}
