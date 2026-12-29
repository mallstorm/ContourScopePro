#pragma once
#include "contour/domain.hpp"
#include <cstdint>
#include <stop_token>
namespace contour {
void validate_dns_registry(const Json& registry);
struct DnsWireAnswer {unsigned rcode=0,addresses=0;bool truncated=false;std::vector<std::string> values;};
std::string dns_wire_query(std::string domain,std::uint16_t type);
DnsWireAnswer dns_wire_answer(const std::string& query,const std::string& reply);
enum class SecureDnsTransport { dot, doq, doh };
struct SecureDnsEndpoint {SecureDnsTransport transport=SecureDnsTransport::dot;std::string host;unsigned short port=853;std::string pinned_peer;std::string https_path;bool strict_public_bootstrap=false;};
SecureDnsEndpoint parse_secure_dns_endpoint(std::string raw,SecureDnsTransport transport,bool public_only=true);
bool custom_dns_id(const std::string& id) noexcept;
struct CustomDnsProfile {std::string id,name,transport,endpoint;};
SecureDnsEndpoint parse_custom_dns_endpoint(const std::string& raw,const std::string& transport,bool public_only=true);
std::string canonical_custom_dns_endpoint(const SecureDnsEndpoint& endpoint);
CustomDnsProfile validate_custom_dns_profile(CustomDnsProfile profile);
std::vector<CustomDnsProfile> decode_custom_dns_profiles(const Json& list);
Json encode_custom_dns_profiles(const std::vector<CustomDnsProfile>& profiles);
Json merge_custom_dns_registry(Json registry,const std::vector<CustomDnsProfile>& profiles);
Json secure_dns_probe_config(const SecureDnsEndpoint& endpoint,const std::string& domain,unsigned short port);
Json secure_dns_route_config(const SecureDnsEndpoint& endpoint,const std::vector<std::string>& domains,unsigned short port,bool fixture=false);
enum class DnsHealthState { answered, no_address, dns_error, transport_error, cancelled };
struct DnsHealth {DnsHealthState state=DnsHealthState::transport_error;unsigned addresses=0,rcode=0;int http_code=0;std::int64_t latency_ms=0;std::string detail,http_protocol;std::vector<std::string> values;std::string endpoint_peer;bool request_attempted=false,valid_resolver_reply=false,upstream_nonresponse=false;};
#ifdef _WIN32
DnsHealth probe_doh(const Url& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop={});
DnsHealth probe_custom_doh_fixture(const SecureDnsEndpoint& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop={});
DnsHealth probe_custom_dns(const std::string& endpoint,const std::string& transport,const std::string& domain,std::uint16_t type,std::stop_token stop={});
DnsHealth probe_secure_dns(const SecureDnsEndpoint& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop={});
#endif
}
