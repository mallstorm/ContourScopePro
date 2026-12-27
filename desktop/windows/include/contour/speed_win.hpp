#pragma once
#include "contour/speed.hpp"
#include "contour/platform.hpp"
namespace contour {
Report run_speed_test(const SpeedSettings&,const std::string& selected_id,const std::string& custom_down,const std::string& custom_up,const std::string& route,std::stop_token={},Progress={});
// Test-only owned loopback, no ordinary caller can supply an arbitrary HTTP endpoint.
Report run_speed_fixture(const SpeedSettings&,const Url& owned_loopback,std::stop_token={},Progress={});
}
