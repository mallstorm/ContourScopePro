#pragma once
#include "contour/domain.hpp"
#include <istream>
#include <span>
namespace contour {
enum class DbIpKind { city,asn };
struct DbIpKey {
    int family=0;
    std::array<unsigned char,16> bytes{};
    std::string text()const;
};
DbIpKey dbip_key(const std::string&);
struct DbIpRow {
    DbIpKey first,last;
    std::string continent,country,region,city,provider;
    std::optional<double> latitude,longitude;
    std::optional<std::uint32_t> asn;
};
// Strict RFC4180, 16KiB record, UTF-8 validation, max 16 fields; no unbounded line allocation.
// Empty optional at EOF (blank records are returned as one empty field).
std::optional<std::vector<std::string>> dbip_csv_record(std::istream& input);
DbIpRow dbip_row(DbIpKind,std::vector<std::string> fields);
bool dbip_header(DbIpKind,const std::vector<std::string>&);
std::vector<std::string> dbip_months(unsigned year,unsigned month);
std::vector<std::string> dbip_cidrs(const DbIpRow&);
bool dbip_ordered(const DbIpRow& previous,const DbIpRow& current);
}
