#pragma once
#include "contour/domain.hpp"
#include <functional>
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
// Compare two complete observations of the same endpoint and source, not partial snapshots.
Report compare_router_reports(const Report& before,const Report& after);
}
