#pragma once
#include "contour/domain.hpp"
#include <cstdint>
#include <stop_token>
namespace contour {
void validate_dns_registry(const Json& registry);
struct DnsWireAnswer {unsigned rcode=0,addresses=0;bool truncated=false;};
std::string dns_wire_query(std::string domain,std::uint16_t type);
DnsWireAnswer dns_wire_answer(const std::string& query,const std::string& reply);
enum class DnsHealthState { answered, no_address, dns_error, transport_error, cancelled };
struct DnsHealth {DnsHealthState state=DnsHealthState::transport_error;unsigned addresses=0,rcode=0;int http_code=0;std::int64_t latency_ms=0;std::string detail,http_protocol;};
#ifdef _WIN32
DnsHealth probe_doh(const Url& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop={});
#endif
}
