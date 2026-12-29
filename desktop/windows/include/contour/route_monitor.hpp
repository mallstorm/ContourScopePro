#pragma once
#include <cstdint>
#include <optional>
#include <vector>
#include <string>
namespace contour {
struct RouteCounterSample {
    std::uint64_t time_ms=0,rx=0,tx=0,rx_errors=0,tx_errors=0,rx_discards=0,tx_discards=0;
    bool link_up=false;
};
struct RouteRatePoint {std::uint64_t time_ms=0;std::optional<double> rx_per_sec,tx_per_sec;};
struct RouteMonitorSnapshot {
    bool active=false,available=false,link_up=false;std::uint64_t total_rx=0,total_tx=0,reset_count=0,start_ms=0,last_ms=0;
    std::uint64_t errors_rx=0,errors_tx=0,discards_rx=0,discards_tx=0;
    std::optional<double> rx_per_sec,tx_per_sec;std::vector<RouteRatePoint> points;
};
// Passive observation only; identity is an in-memory scope, never logged.
struct PhysicalRouteObservation {bool ready=false,other_route=false;std::string identity;};
bool route_resume_same_physical(const std::string& active_identity,const PhysicalRouteObservation& observation) noexcept;
enum class RouteRestoreDecision {idle,waiting,stabilizing,start_once,expired};
class RouteRestoreCoordinator {
    std::uint64_t generation_=0,deadline_=0,first_ms_=0;bool pending_=false;
    std::string candidate_;
public:
    std::uint64_t begin(std::uint64_t now,std::uint64_t wait_ms=120000);
    void cancel() noexcept;
    bool pending()const noexcept{return pending_;}
    std::uint64_t generation()const noexcept{return generation_;}
    RouteRestoreDecision observe(std::uint64_t generation,std::uint64_t now,const PhysicalRouteObservation& observation,bool eligible);
};
enum class PhysicalDriftState {unavailable,stable,suspect,changed};
class PhysicalRouteDriftGuard {
    std::string baseline_;std::optional<std::uint64_t> mismatch_since_;
public:
    void start(const PhysicalRouteObservation& observation);
    PhysicalDriftState observe(const PhysicalRouteObservation& observation,std::uint64_t now);
    bool available()const noexcept{return !baseline_.empty();}
};
class RouteMonitorHistory {
    RouteMonitorSnapshot state_;std::optional<RouteCounterSample> previous_;bool gap_=false;
public:
    void start(std::uint64_t now);
    void stop();
    void observe(std::optional<RouteCounterSample> sample,std::uint64_t now);
    const RouteMonitorSnapshot& snapshot()const noexcept{return state_;}
};
}
