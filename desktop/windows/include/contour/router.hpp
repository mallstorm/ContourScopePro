#pragma once
#include "contour/domain.hpp"
#include <functional>
#include <string_view>
#include <utility>
namespace contour {
enum class RouterKind { routeros, openwrt };
struct RouterEndpoint {RouterKind kind;Url origin;};
RouterEndpoint router_endpoint(RouterKind kind,const std::string& address);
struct RouterHttpReply {int status{};std::string body;};
using RouterHttp=std::function<RouterHttpReply(const std::string& path,bool basic_auth,const std::string& json_body,std::stop_token)>;
struct RouterObservation {std::vector<Fact> facts;std::size_t systems{},interfaces{},leases{};bool partial=false;};
std::string router_ca_pem(std::string bytes);
void validate_router_credentials(const std::string& user,const std::string& secret);
// Only fixed read operations and temporary session login/logout. No generic commands.
RouterObservation read_router(RouterKind kind,const std::string& user,const std::string& secret,RouterHttp http,std::stop_token stop={});
// Exact raw local interface/source/prefix and optional verified network profile.
struct RouterScopeEvidence{std::string raw_key,network_digest;bool loopback=false;};
class RouterScopeGuard{
    RouterScopeEvidence initial_;std::string learned_network_;bool drifted_=false;
public:
    explicit RouterScopeGuard(RouterScopeEvidence initial):initial_(std::move(initial)),learned_network_(initial_.network_digest){}
    bool observe(const RouterScopeEvidence&)noexcept;
    bool comparable()const noexcept;
    const RouterScopeEvidence& initial()const noexcept{return initial_;}
};
std::string router_scope_material(const RouterEndpoint&,std::string_view trust,std::string_view network_digest,std::string_view leaf_digest);
std::optional<std::string> router_snapshot_scope(const Report&);
bool router_reports_comparable(const Report& before,const Report& after);
// Compare only complete same endpoint, trust and confirmed local network receipts.
Report compare_router_reports(const Report& before,const Report& after);
}
