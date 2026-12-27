#pragma once
#include "contour/domain.hpp"
#include <atomic>
namespace contour {
enum class SpeedFormat { bytes_query,mib_query,fixed_file,custom };
struct SpeedServer {std::string id,name,place,ping,down,up;SpeedFormat format=SpeedFormat::bytes_query;};
const std::vector<SpeedServer>& speed_servers();
SpeedServer custom_speed_server(const std::string& download,const std::string& upload);
std::string speed_download_url(const SpeedServer&,std::size_t requested_bytes);
struct SpeedSettings {
    bool automatic=true,do_ping=true,do_down=true,do_up=true,loaded_ping=true;
    unsigned seconds=10,threads=4,pings=10,cap_mib=32;
    std::string unit="mbps";
};
void validate_speed_settings(const SpeedSettings&);
struct LatencyStats {std::optional<double> median_ms,jitter_ms;double missing_percent{};unsigned count{},attempts{};};
LatencyStats latency_stats(const std::vector<std::optional<double>>&);
std::uint64_t reserve_speed_bytes(std::atomic<std::uint64_t>& remaining,std::uint64_t requested);
double speed_mbps(std::uint64_t bytes,double seconds);
std::string speed_value(double mbps,const std::string& unit);
}
