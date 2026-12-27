#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
using DnsName=std::vector<std::string>;
struct DnsSdRecord{
    DnsName name,target;std::uint16_t type=0,port=0;std::uint32_t ttl=0;
    std::array<std::uint8_t,16> address{};std::size_t address_size=0;
};
struct DnsSdResponse{std::uint16_t id=0;std::vector<DnsName> questions;std::vector<DnsSdRecord> records;};
DnsName mdns_type(std::string_view dotted);
std::string mdns_display(const DnsName&);
std::string mdns_key(const DnsName&);
std::vector<std::uint8_t> mdns_ptr_query(const DnsName&,std::uint16_t id);
DnsSdResponse mdns_response(std::span<const std::uint8_t>,std::uint16_t expected_id,const DnsName& expected_question);
struct DnsSdService{DnsName type,instance,target;std::uint16_t port=0;std::vector<std::string> ipv4;};
std::vector<DnsSdService> mdns_services(const std::vector<DnsSdRecord>&,const std::vector<DnsName>& allowed_types);
}
