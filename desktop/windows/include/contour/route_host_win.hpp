#pragma once
#include "contour/tunnel_plan.hpp"
#include <filesystem>
#include <memory>
namespace contour {
enum class RouteHostPhase { off, awaiting_admin, starting, ready, stopping, error };
class NativeRouteHost {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeRouteHost();~NativeRouteHost();
    NativeRouteHost(const NativeRouteHost&)=delete;NativeRouteHost& operator=(const NativeRouteHost&)=delete;
    // Must be called only after explicit user action; starts UAC elevation in worker.
    void start(Json request);
    void request_stop() noexcept;
    void wait_stop() noexcept;
    bool rollback_confirmed()const;
    RouteHostPhase phase()const;
    std::string error()const;
    std::vector<CardPoolTelemetry> card_pool_telemetry()const; // fresh same-session private pipe observations
    std::string adapter_guid()const; // exact identity of the currently ready owned interface
};
// Test-only caller is built into a separate CTest executable, never used by UI.
bool validate_route_host_fixture(const std::filesystem::path& helper,Json request,std::string& error);
}
