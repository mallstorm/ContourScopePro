#pragma once
#include "contour/tunnel_plan.hpp"
#include <filesystem>
#include <memory>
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
    void start_common(const std::filesystem::path&,const TunnelOptions&,bool,const std::filesystem::path&);
public:
    NativeTunnelRun();~NativeTunnelRun();
    NativeTunnelRun(const NativeTunnelRun&)=delete;NativeTunnelRun& operator=(const NativeTunnelRun&)=delete;
    void start(const std::filesystem::path& xray,const TunnelOptions& plan);
    // Disposable CI only: strict lab namespace and two isolated benchmark routes.
    void start_fixture(const std::filesystem::path& xray,const TunnelFixture& fixture);
    // Disposable full fixture only, records core diagnostics without user profiles.
    void start_full_fixture(const std::filesystem::path& xray,const TunnelOptions& plan,const std::filesystem::path& log);
    TunnelRunPhase poll();
    bool stop() noexcept; // true only if the graceful stop and baseline restoration were observed
    std::string error() const;
    std::vector<CardPoolTelemetry> card_pool_telemetry() const;
};
}
