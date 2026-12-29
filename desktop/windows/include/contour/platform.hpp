#pragma once
#include "domain.hpp"
#include <functional>
namespace contour {
struct Adapter { std::string name, addresses, dns, gateway; bool up{}; unsigned index{},type{},ipv6_index{}; };
std::vector<Adapter> local_adapters();
std::vector<std::string> resolve_source_host(const std::string& host,std::stop_token stop={});
std::string local_connection_label();
std::vector<Fact> wlan_status();
struct ProbeOptions {
    Url target;
    SiteRule rule;
    std::size_t body_limit=2u*1024u*1024u;
    int timeout_ms=3000;
    int total_timeout_ms=20000;
    int redirect_limit=5;
    bool blocking=false,trace_network=false;
    std::string route_context="Текущая сеть Windows; системный HTTP-прокси не используется";
};
using Progress=std::function<void(const Fact&)>;
Report diagnose(const ProbeOptions&,std::stop_token={},Progress={});
// ICMP native diagnostics for an explicit IP only. Bounded, cancellable between probes.
std::vector<Fact> trace_ip(const std::string& literal,unsigned max_hops=16,std::stop_token={},Progress={});
Report diagnose_local(std::stop_token={},Progress={});
std::wstring wide(const std::string&);
std::string utf8(const std::wstring&);
}
