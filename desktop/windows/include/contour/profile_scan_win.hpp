#pragma once
#include "gateway_win.hpp"
#include <stop_token>
namespace contour {
enum class ProfileHealthState { reachable, unexpected_http, unavailable, cancelled };
struct ProfileHealth {ProfileHealthState state=ProfileHealthState::unavailable;int http_code=0;long long latency_ms=0;std::string detail;};
// Uses a dedicated authenticated loopback HTTP ingress on a child Xray, never the active system route.
// Verify an exact owned local SOCKS5 listener (authenticated Xray or native ByeDPI), never direct fallback.
ProfileHealth probe_gateway_binding(const GatewayProbeBinding& binding,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
// One HTTPS HEAD to the exact public A/AAAA supplied by the selected resolver.
 // No system DNS, proxy or alternative address is used for the target.
ProfileHealth probe_dns_address_https(const Url& target,const std::string& address,std::stop_token stop={});
 // Disposable owned TLS fixture: only contour-ci.example.com on IPv4 loopback.
ProfileHealth probe_dns_address_https_fixture(const Url& target,const std::string& address,std::stop_token stop={});
// HEAD only, reports the actual strict TLS/HTTP result through the owned listener.
ProfileHealth probe_gateway_https_head(const GatewayProbeBinding& binding,const Url& target,std::stop_token stop={});
// Native classic proxy scanner (HTTP CONNECT / HTTPS proxy / SOCKS4/4a/5).
 // Exact literal peer pinned; no child core or direct fallback.
bool classic_proxy_protocol(const GatewayProfile& profile) noexcept;
ProfileHealth probe_classic_proxy(const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
enum class ProxyAnonymity {unknown,transparent,anonymous,elite};
struct ProxyExitObservation {std::string ip,country,detail;ProxyAnonymity anonymity=ProxyAnonymity::unknown;};
 // This is a limited observation, not a guarantee of anonymity.
std::string proxy_anonymity_label(ProxyAnonymity value);
std::string observe_current_reference_ip(std::stop_token stop={});
ProxyExitObservation observe_classic_identity(const GatewayProfile& profile,const std::string& reference,std::stop_token stop={});
std::string observe_reference_ip_fixture(const Url& owned,std::stop_token stop={});
ProxyExitObservation observe_classic_identity_fixture(const GatewayProfile& profile,const Url& owned_exit,const Url& owned_headers,const std::string& reference,std::stop_token stop={});
 // Explicit separate external IP/country query, never inferred from host geography.
ProxyExitObservation observe_classic_exit(const GatewayProfile& profile,std::stop_token stop={});
 // Controlled TLS fixture using exact caller-specified owned endpoint.
ProxyExitObservation observe_classic_exit_fixture(const GatewayProfile& profile,const Url& owned,std::stop_token stop={});
ProfileHealth scan_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
}
