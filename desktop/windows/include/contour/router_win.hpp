#pragma once
#include "contour/router.hpp"
#include "contour/platform.hpp"
#include <filesystem>
namespace contour {
// HTTPS only, independently authorized single on-link private IPv4 endpoint.
RouterScopeEvidence observe_router_scope(const RouterEndpoint&) noexcept;
Report diagnose_router(const RouterEndpoint&,const std::string& user,const std::string& secret,std::stop_token stop={},const std::string& trusted_pem={},const std::optional<RouterScopeEvidence>& approved_scope={},std::function<bool()> approval_current={});
std::string read_router_ca_file(const std::filesystem::path& path);
}
