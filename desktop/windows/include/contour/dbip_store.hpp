#pragma once
#include "contour/dbip.hpp"
#include <filesystem>
#include <functional>
namespace contour {
struct DbIpStatus {DbIpKind kind=DbIpKind::city;std::string source;std::uint64_t rows=0;};
struct DbIpSearch {std::string country,region,city,provider;std::optional<std::uint32_t> asn;unsigned offset=0,limit=50;};
using DbIpProgress=std::function<void(std::uint64_t,const std::string&)>;
DbIpStatus build_dbip_staging(const std::filesystem::path& new_file,DbIpKind,std::istream&,std::string source,std::stop_token={},DbIpProgress={});
DbIpStatus dbip_status(const std::filesystem::path&,DbIpKind,bool full_check=false,std::stop_token={});
std::optional<DbIpRow> dbip_lookup(const std::filesystem::path&,DbIpKind,const DbIpKey&);
std::vector<DbIpRow> dbip_search(const std::filesystem::path&,DbIpKind,const DbIpSearch&,std::stop_token={});
}
