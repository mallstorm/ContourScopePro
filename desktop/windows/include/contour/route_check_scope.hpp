#pragma once
#include <set>
#include <string>
#include <vector>
#include <cstddef>
namespace contour {
// Exact reviewed service hosts only. Never infer a target from an EXE name, a
// wildcard/suffix, a profile name, or a private/custom DNS label.
struct RouteCheckTargets {std::vector<std::string> hosts;std::size_t total=0,skipped=0;};
inline RouteCheckTargets route_check_targets(const std::vector<std::string>& domains,const std::set<std::string>& explicit_allow,std::size_t limit=8){
    RouteCheckTargets out;std::set<std::string> unique;
    for(const auto& host:domains){if(!unique.insert(host).second)continue;++out.total;if(!explicit_allow.contains(host)||out.hosts.size()>=limit){++out.skipped;continue;}out.hosts.push_back(host);}
    return out;
}
// Once the explicitly approved scope is observed changed, never revive this
// request sequence if the original config/network later returns.
struct RouteCheckScopeGuard{
    bool lost=false;
    bool observe(bool exact,bool fresh,bool cancelled)noexcept{if(!exact||!fresh||cancelled)lost=true;return !lost;}
};
template<class Card>bool route_check_card_matches(const Card& approved,const Card& actual){
    return approved.id==actual.id&&approved.mode==actual.mode&&approved.enabled==actual.enabled&&approved.domains==actual.domains&&approved.executables==actual.executables&&approved.provider_id==actual.provider_id&&approved.dns_transport==actual.dns_transport&&approved.profile_id==actual.profile_id&&approved.reserve==actual.reserve&&approved.auto_reserve==actual.auto_reserve&&approved.rotation_seconds==actual.rotation_seconds&&approved.score_best==actual.score_best;
}
struct RouteCheckHttpEvidence{bool response=false,successful=false;};
inline RouteCheckHttpEvidence route_check_http(bool strict_verified,int status)noexcept{const bool response=strict_verified&&status>=100&&status<=599;return {response,response&&status>=200&&status<400};}
inline bool route_check_complete_scope(const RouteCheckTargets& targets,std::size_t actually_measured,bool unchanged,bool cancelled) noexcept{
    return unchanged&&!cancelled&&!targets.hosts.empty()&&!targets.skipped&&actually_measured==targets.total&&actually_measured==targets.hosts.size();
}
}
