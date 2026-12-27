#pragma once
#include "iptv.hpp"
namespace contour {
struct Guide {std::vector<TvProgram> programs;std::size_t skipped{};};
Guide parse_xmltv(const std::string& xml);
}
