#pragma once
#include "contour/tunnel_plan.hpp"
#include <filesystem>
#include <memory>
#include <functional>
namespace contour {
enum class RouteHostPhase { off, awaiting_admin, starting, ready, stopping, error };
class NativeRouteHost {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeRouteHost();~NativeRouteHost();
    NativeRouteHost(const NativeRouteHost&)=delete;NativeRouteHost& operator=(const NativeRouteHost&)=delete;
    // Must be called only after explicit user action; starts UAC elevation in worker.
    void start(Json request,std::function<bool(const Json&)> persist_baseline={});
    void request_stop() noexcept;
    void wait_stop() noexcept;
    bool rollback_confirmed()const;
    RouteHostPhase phase()const;
    std::string error()const;
    std::string stage()const;
    Json rollback_status()const;
    bool accept_verified_recovery(const Json& assessment);
    std::vector<CardPoolTelemetry> card_pool_telemetry()const;
    std::vector<RouteTrafficRow> route_traffic()const; // fresh same-session private pipe observations
    std::string adapter_guid()const; // exact identity of the currently ready owned interface
};
// Explicit, elevated, read-only recovery inspection; never installs or removes routes.
Json inspect_route_recovery_elevated(const Json& receipt,std::string& error);
// Test-only caller is built into a separate CTest executable, never used by UI.
bool validate_route_host_fixture(const std::filesystem::path& helper,Json request,std::string& error);
bool validate_route_recovery_protocol_fixture(const std::filesystem::path& helper,Json request,int scenario,std::string& error);
}
