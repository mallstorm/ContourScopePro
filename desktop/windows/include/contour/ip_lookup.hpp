#pragma once
#include "domain.hpp"
namespace contour {
enum class LookupKind { ipv4, ipv6, asn };
struct LookupTarget {
    LookupKind kind=LookupKind::ipv4;
    std::string canonical;
    std::uint32_t asn=0;
    bool public_scope=false;
};
LookupTarget parse_lookup_target(std::string value);
std::string rdap_bootstrap_url(LookupKind kind);
// Selects longest matching address prefix or narrowest AS range; only the five official HTTPS RIRs.
Url rdap_query_url(const Json& bootstrap,const LookupTarget& target);
Url rdap_redirect_url(const Url& current,const std::string& location,const LookupTarget& target);
// Registration records and BGP observation are different facts; no contact or raw response data retained.
std::vector<Fact> rdap_registration(const Json& response,const LookupTarget& target);
std::vector<Fact> ripe_network_info(const Json& response,const LookupTarget& target);
std::string parse_public_ip_response(const Json& response,LookupKind expected);
}
