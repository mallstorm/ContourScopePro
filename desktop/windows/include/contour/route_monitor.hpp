#pragma once
#include <cstdint>
#include <optional>
#include <vector>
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
class RouteMonitorHistory {
    RouteMonitorSnapshot state_;std::optional<RouteCounterSample> previous_;bool gap_=false;
public:
    void start(std::uint64_t now);
    void stop();
    void observe(std::optional<RouteCounterSample> sample,std::uint64_t now);
    const RouteMonitorSnapshot& snapshot()const noexcept{return state_;}
};
}
