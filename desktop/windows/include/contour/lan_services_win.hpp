#pragma once
#include "contour/lan_win.hpp"
namespace contour {
Report diagnose_lan_services(const LanScope&,const std::string& route,std::stop_token={},Progress={});
}
