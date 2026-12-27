#pragma once
#include <string>
#include <string_view>
#include <vector>
namespace contour {
struct SmbEndpoint{std::string host,share,domain,user;unsigned short port=445;};
SmbEndpoint smb_endpoint(std::string_view host,std::string_view port,std::string_view share,std::string_view domain,std::string_view user);
std::string smb_component(std::string_view name);
std::vector<std::string> smb_path(std::string_view relative);
std::string smb_join(const std::vector<std::string>&);
}
