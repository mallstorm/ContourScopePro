#pragma once
#include "contour/ip_lookup.hpp"
#include "contour/platform.hpp"
namespace contour {
// Strict HTTPS JSON document transport. Production callers choose fixed public provider URLs.
// No automatic redirects, cookies, auth, proxy or TLS bypass.
struct LookupDocument {int status=0;Json body;std::string location,local_source;};
LookupDocument lookup_document(const Url& endpoint,std::size_t max_bytes,std::stop_token stop={});
Report diagnose_ip_lookup(const LookupTarget& target,bool bgp,const std::string& route,std::stop_token stop={},Progress progress={});
Report diagnose_external_ip(LookupKind family,const std::string& route,std::stop_token stop={},Progress progress={});
}
