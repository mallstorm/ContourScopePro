#pragma once
#include "gateway_win.hpp"
#include <stop_token>
namespace contour {
enum class ProfileHealthState { reachable, unexpected_http, unavailable, cancelled };
struct ProfileHealth {ProfileHealthState state=ProfileHealthState::unavailable;int http_code=0;long long latency_ms=0;std::string detail;};
// Uses a dedicated authenticated loopback HTTP ingress on a child Xray, never the active system route.
// Verify an exact owned local SOCKS5 listener (authenticated Xray or native ByeDPI), never direct fallback.
ProfileHealth probe_gateway_binding(const GatewayProbeBinding& binding,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
}
