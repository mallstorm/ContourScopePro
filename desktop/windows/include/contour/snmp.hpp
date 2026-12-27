#pragma once
#include <cstdint>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
using SnmpOid=std::vector<std::uint32_t>;
struct SnmpValue {SnmpOid oid;std::string value,type;bool end=false;};
SnmpOid snmp_oid(std::string_view text);
std::string snmp_oid_text(const SnmpOid& oid);
bool snmp_in_branch(const SnmpOid& root,const SnmpOid& value);
std::vector<std::uint8_t> snmp_query(std::string_view community,std::uint32_t id,const SnmpOid& oid,bool next);
SnmpValue snmp_response(std::span<const std::uint8_t> packet,std::string_view community,std::uint32_t id);
#ifdef _WIN32
struct SnmpScan {std::vector<SnmpValue> rows;std::string note;bool cancelled=false,complete=false;};
SnmpScan snmp_read(std::string host,unsigned short port,std::string community,SnmpOid root,bool walk,std::stop_token stop);
#endif
}
