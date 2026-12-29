#pragma once
#include "contour/tunnel_plan.hpp"
#include <filesystem>
#include <memory>
#include <stop_token>
#include <functional>
#include <cstdint>
namespace contour {
enum class TunnelRunPhase { off, starting, ready, error };
struct TunnelFixture {
    std::string name,guid,gateway6,host6;
    std::string client_path;
    unsigned short tcp_port=0,udp_port=0;
};
// Requires an elevated console host, never installs at ordinary app startup.
// The production entry consumes a validated plan, not arbitrary core JSON.
class NativeTunnelRun {
    struct Impl;std::unique_ptr<Impl> p_;
    void start_common(const std::filesystem::path&,const TunnelOptions&,bool,const std::filesystem::path&,std::stop_token={},std::optional<Url> fixture_control={});
public:
    NativeTunnelRun();~NativeTunnelRun();
    NativeTunnelRun(const NativeTunnelRun&)=delete;NativeTunnelRun& operator=(const NativeTunnelRun&)=delete;
    void start(const std::filesystem::path& xray,const TunnelOptions& plan,const Json& acknowledged_baseline={},std::stop_token stop={});
    // Disposable CI only: strict lab namespace and two isolated benchmark routes.
    void start_fixture(const std::filesystem::path& xray,const TunnelFixture& fixture);
    // Disposable full fixture only, records core diagnostics without user profiles.
    void start_full_fixture(const std::filesystem::path& xray,const TunnelOptions& plan,const std::filesystem::path& log,bool owned_vless_tls=false,bool traffic_fixture=false,std::optional<Url> fixture_control={});
    std::uint32_t terminate_owned_dns_fixture(); // exact hosted disposable fixture only
    TunnelRunPhase poll(std::stop_token stop={});
    bool stop() noexcept; // true only if the graceful stop and baseline restoration were observed
    std::string error() const;
    bool rollback_confirmed() const;
    void set_stage_observer(std::function<void(const std::string&)> observer);
    Json rollback_status() const;
    std::vector<CardPoolTelemetry> card_pool_telemetry() const;
    std::vector<RouteTrafficRow> route_traffic() const;
    bool verify_owned_metrics_fixture(unsigned short owned_port) const;
    bool owned_metrics_fixture_closed() const;
};
// Safe digests only, plus exact adapter GUID and host process lifetime. No server credentials or addresses.
Json capture_route_recovery_baseline(const std::string& guid);
bool valid_route_recovery_baseline(const Json& receipt) noexcept;
// Read-only boot checkpoint for explicit legacy re-baselining.
Json route_restart_checkpoint();
bool route_restart_observed(const Json& before,const Json& after) noexcept;
Json assess_route_recovery(const Json& receipt,bool check_ordinary_https=false,std::stop_token stop={});
}
