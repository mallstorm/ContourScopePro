#pragma once
#include "route_monitor.hpp"
#include <memory>
#include <string>
namespace contour {
// Read the one exact GUID of our tunnel adapter, not all network interfaces.
// Does not send traffic, change routing, or enumerate process/destination data.
std::optional<RouteCounterSample> read_route_adapter(const std::string& guid);
// Actual default egress/DNS observation, no traffic; exclude only the exact owned tunnel GUID.
PhysicalRouteObservation read_physical_route_network(const std::string& owned_guid={});
class NativeRouteMonitor {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeRouteMonitor();~NativeRouteMonitor();
    NativeRouteMonitor(const NativeRouteMonitor&)=delete;NativeRouteMonitor& operator=(const NativeRouteMonitor&)=delete;
    // Empty GUID stops observations, preserving the previous aggregate history in memory.
    void select(std::string guid);
    RouteMonitorSnapshot snapshot()const;
};
}
