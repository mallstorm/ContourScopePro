#pragma once
#include "profile_scan_win.hpp"
#include "store.hpp"
#include <map>
#include <algorithm>
#include <compare>
namespace contour {
struct ScannerRatingScope {std::string network,criteria;bool valid()const;auto operator<=>(const ScannerRatingScope&)const=default;};
struct ScannerRatingUpdate {std::string profile;long long latency_ms=-1;std::string at;};
struct ScannerRatingSummary {unsigned checks=0,successes=0;long long median_ms=-1;bool last_success=false;std::string at;};
using ScannerRatingMap=std::map<std::string,ScannerRatingSummary>;
inline bool scanner_control_ok(const ScanControl& c){return !c.cancelled&&!c.dns_error&&c.first==204&&c.second==204;}
// A measurable failure needs actual target TLS/HTTP or verified remote proxy socket evidence.
// A local core launch failure, plaintext reply, rate limiting or canceled/inconclusive result is not scored.
inline std::optional<long long> scanner_rating_observation(const ProfileHealth& h,bool https_criterion,bool actual_remote_tcp_failure=false){
    if(!https_criterion||h.state==ProfileHealthState::cancelled||h.state==ProfileHealthState::inconclusive||h.http_code==429)return {};
    const auto& s=h.stages;
    if(h.state==ProfileHealthState::reachable&&s.target_secure&&s.target_tls.state==ProfileStageState::confirmed&&s.target_http.state==ProfileStageState::confirmed&&s.observed_http>=100&&s.observed_http<=599&&h.latency_ms>=0&&h.latency_ms<=60000)return h.latency_ms;
    if(h.state!=ProfileHealthState::unavailable&&h.state!=ProfileHealthState::unexpected_http)return {};
    if(actual_remote_tcp_failure||(!s.local_gateway&&s.peer_tcp.state==ProfileStageState::failed)||(s.target_secure&&s.peer_tcp.state==ProfileStageState::confirmed&&s.target_tls.state==ProfileStageState::failed)||(s.target_secure&&s.target_tls.state==ProfileStageState::confirmed&&s.target_http.state==ProfileStageState::confirmed))return -1;
    return {};
}
inline bool scanner_rating_precedes(const ScannerRatingSummary& a,const ScannerRatingSummary& b){
    if(!a.checks||!b.checks)return a.checks>b.checks;
    const auto a_rate=a.successes*b.checks,b_rate=b.successes*a.checks;if(a_rate!=b_rate)return a_rate>b_rate;
    if(a.checks!=b.checks)return a.checks>b.checks;
    if(a.median_ms>=0&&b.median_ms>=0&&a.median_ms!=b.median_ms)return a.median_ms<b.median_ms;
    return false;
}
std::string scanner_scope_digest(const std::string& value);
std::string scanner_observed_network();
std::string scanner_source_criteria();
std::string scanner_saved_criteria(const Url& target,int expected);
ScannerRatingMap load_scanner_ratings(const Store& store,const ScannerRatingScope& scope,const std::vector<std::string>& ids={},std::stop_token stop={});
inline bool scanner_rating_commit_allowed(const ScannerRatingScope& scope,const std::string& observed,const ScanControl& before,const ScanControl& after,bool unchanged,bool complete,bool cancelled){return scope.valid()&&scope.network==observed&&scanner_control_ok(before)&&scanner_control_ok(after)&&unchanged&&complete&&!cancelled;}
// Independent bucket writes; reports exact count persisted. A failed bucket stops and reports failure, earlier valid buckets remain.
struct ScannerRatingSave {std::size_t saved=0,failed=0;};
ScannerRatingSave save_scanner_ratings(Store& store,const ScannerRatingScope& scope,const std::vector<ScannerRatingUpdate>& updates);
}
