#pragma once
#include <set>
#include "gateway_win.hpp"
#include "dns_health.hpp"
#include <stop_token>
#include <functional>
#include <mutex>
#include <chrono>
#include <array>
#include <optional>
#include <vector>
namespace contour {
enum class ProfileHealthState { reachable, unexpected_http, unavailable, cancelled, inconclusive };
// A receipt describes only the observed hop, never a proxy's hidden remote DNS/TCP.
enum class ProfileStageState { unmeasured, confirmed, failed, not_applicable };
struct ProfileStage {ProfileStageState state=ProfileStageState::unmeasured;std::optional<long long> ms;};
struct ProfileStageReceipt {
    ProfileStage proxy_dns,peer_tcp,target_tls,target_http;
    bool local_gateway=false,target_secure=false;
    int expected_http=0,observed_http=0;
    std::string target_host;
};
struct ProfileHealth {ProfileHealthState state=ProfileHealthState::unavailable;int http_code=0;long long latency_ms=0;std::string detail;ProfileStageReceipt stages;};
std::string profile_stage_label(const ProfileStage& stage);
std::string profile_http_stage_label(const ProfileStageReceipt& receipt);
// Exact criteria comparison uses the complete URL in memory; no paths/queries are displayed or persisted.
bool profile_scan_same_criteria(const std::string& old_target,int old_code,const std::string& new_target,int new_code) noexcept;
struct ProfileServiceReceipt {unsigned targets=0,observed=0,local_tcp=0,tls=0,reachable=0,control_targets=0,control_ok=0;std::string http_codes;bool complete=false,passed=false;};
ProfileServiceReceipt summarize_service_receipt(const std::vector<ProfileHealth>& targets,unsigned target_count,const std::vector<ProfileHealth>& controls,unsigned control_count,bool cancelled);
bool service_receipt_current(bool owned_binding_valid,const std::string& measured_network,const std::string& current_network,std::uint64_t measured_route,std::uint64_t current_route) noexcept;
// Shared dispatch for all / one selected saved row; out-of-range selection rejects rather than scanning all.
std::vector<std::size_t> profile_scan_indices(std::size_t count,std::optional<std::size_t> selected={});
// Independent control endpoints are contacted directly on the current Windows route,
// without system HTTP proxy, redirects, or TLS bypass; not proof of a physical route.
struct ScanControl {int first=0,second=0;bool dns_error=false;bool cancelled=false;};
ScanControl probe_scan_controls(std::stop_token stop={});
ScanControl probe_scan_controls_fixture(const Url& first,const Url& second,std::stop_token stop={});
std::string scan_control_label(const ScanControl& control);
// Three independent, bounded HTTPS control endpoints. Only hosts outside the
// selected domain policies are eligible. A control must succeed before AND after.
struct RouteControlDetail {bool attempted=false;int curl_code=-1;bool dns=false,tcp=false,tls=false;long long elapsed_ms=0;std::string peer;};
struct RouteConnectivity {std::array<int,3> code{};std::array<RouteControlDetail,3> detail{};};
std::string route_connectivity_detail(const RouteConnectivity& value);
// Diagnostics only: reuse exact successful previously observed public peer and preserve TLS hostname.
RouteConnectivity probe_route_connectivity_pinned(const RouteConnectivity& before,unsigned mask,std::stop_token stop={});
const std::array<std::string,3>& route_control_hosts();
RouteConnectivity probe_route_connectivity(unsigned mask,std::stop_token stop={});
RouteConnectivity probe_route_connectivity_fixture(const std::array<Url,3>& targets,unsigned mask,std::stop_token stop={});
bool route_connectivity_healthy(const RouteConnectivity& value) noexcept;
bool route_connectivity_retained(const RouteConnectivity& before,const RouteConnectivity& after) noexcept;
class ScanFailureGuard {
    std::mutex mutex_;
    std::function<ScanControl()> probe_;
    ScanControl control_{};
    std::size_t streak_=0,threshold_;
    bool checked_=false,threshold_checked_=false;
    std::chrono::steady_clock::time_point checked_at_{};
    void refresh();
public:
    explicit ScanFailureGuard(std::function<ScanControl()> probe,std::size_t threshold=8);
    void prepare();
    ProfileHealth filter(ProfileHealth result);
    std::string summary();
};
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
// DPI named SOCKS runtime path. Transport-only HEAD is never an assertion of content access.
enum class DpiPayloadKind { none, html, jpeg, png };
struct DpiTargetRule {std::string url;int expected_http=0;std::string marker;bool transport_only=false;DpiPayloadKind payload=DpiPayloadKind::none;std::size_t minimum_bytes=0;};
unsigned dpi_optional_transport_required(unsigned optional_count) noexcept;
bool dpi_two_rounds_confirmed(bool first,bool second,bool first_control,bool second_control,bool complete) noexcept;
std::vector<DpiTargetRule> dpi_service_targets(const std::string& service,bool full);
std::vector<DpiTargetRule> dpi_control_targets(bool full);
ProfileHealth probe_gateway_dpi_target(const GatewayProbeBinding& binding,const DpiTargetRule&,std::stop_token stop={});
// A provider/transport comparison preserves actual per-domain DNS and HTTPS
// observations. HTTPS response codes are not proof of account access.
// Observation generations invalidate old results permanently after an observed network/route transition.
struct DnsObservationStamp {std::string network;std::uint64_t route=0,generation=0;bool operator==(const DnsObservationStamp&)const=default;};
struct DnsObservationClock {
    DnsObservationStamp stamp;
    DnsObservationStamp observe(std::string network,std::uint64_t route){
        if(stamp.network!=network||stamp.route!=route){stamp.network=std::move(network);stamp.route=route;++stamp.generation;}
        return stamp;
    }
};
inline bool dns_observation_current(const DnsObservationStamp& initial,const DnsObservationStamp& now,bool complete){return complete&&!initial.network.empty()&&initial==now;}
struct DnsMatrixTarget {std::string service;Url target;};
struct DnsMatrixHost {DnsMatrixTarget target;DnsHealth a,aaaa;std::optional<ProfileHealth> ipv4,ipv6;};
struct DnsMatrixRow {
    std::string id,name,transport,endpoint;std::size_t requested=0;std::vector<DnsMatrixHost> hosts;
    std::size_t https_ok=0,http_response=0,dns_answered=0;std::int64_t avg_dns_ms=0;bool complete=false;
};
using DnsTargetSignature=std::set<std::pair<std::string,std::string>>;
DnsTargetSignature dns_target_signature(const std::vector<DnsMatrixTarget>& targets);
bool dns_matrix_current(const DnsMatrixRow& row,const std::string& endpoint,const DnsTargetSignature& required,const DnsObservationStamp& initial,const DnsObservationStamp& now,bool batch_complete);
DnsMatrixRow probe_dns_matrix(std::string id,std::string name,std::string transport,const std::string& endpoint,const std::vector<DnsMatrixTarget>& targets,std::stop_token stop={},const std::function<bool()>& unchanged={});
DnsMatrixRow probe_dns_matrix_fixture(const Url& endpoint,const std::vector<DnsMatrixTarget>& targets,std::stop_token stop={},const std::function<bool()>& unchanged={});
bool dns_matrix_precedes(const DnsMatrixRow& a,const DnsMatrixRow& b) noexcept;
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
// Default collected-source scan: two fixed independent strict HTTPS 204 endpoints;
 // no cleartext fallback. A selected custom saved-profile target is unchanged.
struct SourceTcpCheck {bool applicable=false,connected=false,cancelled=false;long long ms=0;bool connect_attempted=false,remote_failure=false;};
SourceTcpCheck source_tcp_preflight(const GatewayProfile& pinned,std::stop_token stop={});
SourceTcpCheck source_tcp_preflight_fixture(const GatewayProfile& owned,std::stop_token stop={});
ProfileHealth scan_source_profile(const std::filesystem::path& exe,const GatewayProfile& profile,std::stop_token stop={});
ProfileHealth scan_source_profile_fixture(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& first,const Url& second,std::stop_token stop={});
// Internal native local TCP relay: pinned authenticated HTTPS CONNECT using Schannel,
 // target bytes remain opaque. Call only with an authenticated nonblocking local socket.
bool relay_https_connect_proxy(const GatewayProfile& profile,const std::string& target_host,unsigned short target_port,std::uintptr_t local_socket,const std::function<bool()>& on_connected,const std::function<bool()>& alive,std::stop_token stop={});
ProfileHealth scan_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker={},std::stop_token stop={});
}
