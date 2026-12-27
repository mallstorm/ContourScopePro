#pragma once
#include "contour/router.hpp"
#include "contour/platform.hpp"
#include <filesystem>
namespace contour {
// HTTPS only, independently authorized single on-link private IPv4 endpoint.
Report diagnose_router(const RouterEndpoint&,const std::string& user,const std::string& secret,std::stop_token stop={},const std::string& trusted_pem={});
std::string read_router_ca_file(const std::filesystem::path& path);
}
