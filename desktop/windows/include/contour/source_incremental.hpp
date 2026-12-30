#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
namespace contour {
inline constexpr std::size_t incremental_source_cap=60000,incremental_membership_cap=20000,incremental_due_cap=150;
inline constexpr std::int64_t incremental_working_due_seconds=7*60;
inline bool incremental_sha(std::string_view s){return s.size()==64&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
inline bool incremental_utc(std::int64_t s){return s>=946684800&&s<4102444800LL;} // 2000–2100, UTC seconds
enum class IncrementalMeasured{working,nonworking};
struct SourceScanReceipt{
    std::string profile,provenance,network,criteria;
    std::int64_t measured_utc=0;IncrementalMeasured measured=IncrementalMeasured::working;
    bool valid()const{return incremental_sha(profile)&&incremental_sha(provenance)&&incremental_sha(network)&&incremental_sha(criteria)&&incremental_utc(measured_utc)&&(measured==IncrementalMeasured::working||measured==IncrementalMeasured::nonworking);}
    bool operator==(const SourceScanReceipt&)const=default;
};
using IncrementalDigest=std::function<std::string(const std::string&)>;
inline void incremental_frame(std::string& out,std::string_view field){out+=std::to_string(field.size());out+=':';out+=field;}
inline std::string incremental_digest(const IncrementalDigest& digest,const std::string& framed){
    if(!digest)return {};auto h=digest(framed);return incremental_sha(h)?h:std::string{};
}
// Canonical, length-framed identity helpers. Inputs may include private URL or
// validators, but only the returned digest is admissible in freshness metadata.
inline std::string incremental_source_definition(std::string_view registry,std::string_view id,
    std::string_view url,std::string_view protocol,const IncrementalDigest& digest){
    if(!incremental_sha(registry)||id.empty()||id.size()>80||url.empty()||url.size()>4096||protocol.empty()||protocol.size()>32)return {};
    std::string framed="source-definition-v1";for(auto x:{registry,id,url,protocol})incremental_frame(framed,x);
    return incremental_digest(digest,framed);
}
inline std::string incremental_source_validators(std::string_view etag,std::string_view modified,const IncrementalDigest& digest){
    auto good=[](std::string_view s){return s.size()<=512&&std::all_of(s.begin(),s.end(),[](unsigned char c){return c>=32&&c<127;});};
    if((etag.empty()&&modified.empty())||!good(etag)||!good(modified))return {};
    std::string framed="source-validators-v1";incremental_frame(framed,etag);incremental_frame(framed,modified);return incremental_digest(digest,framed);
}
inline std::string incremental_selected_scope(std::string_view registry,
    const std::map<std::string,std::string>& selected,const IncrementalDigest& digest){
    if(!incremental_sha(registry)||selected.empty()||selected.size()>128)return {};
    std::string framed="source-selection-v1";incremental_frame(framed,registry);
    for(const auto& [id,def]:selected){if(id.empty()||id.size()>80||!incremental_sha(def))return {};incremental_frame(framed,id);incremental_frame(framed,def);}
    return incremental_digest(digest,framed);
}
// Exact per-source definition includes registry edition/version and the full scoped
// ID/URL/protocol (caller supplies canonical SHA, never raw values in receipts).
struct IncrementalSourceMembership{
    std::string definition,content,validators;std::size_t count=0;
    bool valid()const{return incremental_sha(definition)&&incremental_sha(content)&&(validators.empty()||incremental_sha(validators))&&count&&count<=incremental_membership_cap;}
    bool operator==(const IncrementalSourceMembership&)const=default;
};
// Only a complete, unambiguous currently observed list can authorize freshness.
// Duplicates mapping to one canonical ID are conservatively unknown, not normalized
// away; the caller must also signal ambiguity/truncation/global-cap filtering.
inline std::optional<IncrementalSourceMembership> incremental_source_membership(
    std::string definition,std::string validators,std::vector<std::string> profiles,
    bool complete,bool ambiguous,const IncrementalDigest& digest,std::stop_token stop={}){
    if(!complete||ambiguous||stop.stop_requested()||!incremental_sha(definition)||(!validators.empty()&&!incremental_sha(validators))||profiles.empty()||profiles.size()>incremental_membership_cap)return {};
    std::sort(profiles.begin(),profiles.end());
    if(std::adjacent_find(profiles.begin(),profiles.end())!=profiles.end())return {};
    std::string canonical="source-membership-v1";incremental_frame(canonical,definition);
    for(const auto& profile:profiles){if(stop.stop_requested()||!incremental_sha(profile))return {};incremental_frame(canonical,profile);}
    auto hash=incremental_digest(digest,canonical);
    if(stop.stop_requested()||hash.empty())return {};
    return IncrementalSourceMembership{std::move(definition),std::move(hash),std::move(validators),profiles.size()};
}
// Build once per complete source, then validate individual row provenance in
// O(log n) membership tests. The sorted canonical IDs are transient in-memory
// proof, not raw profiles or credentials. Do not build from an unavailable
// or interrupted source; 304 additionally requires the explicit exact gate below.
class IncrementalSourceInventory{
    IncrementalSourceMembership membership_;
    std::vector<std::string> profiles_;
    IncrementalSourceInventory(IncrementalSourceMembership m,std::vector<std::string> p):membership_(std::move(m)),profiles_(std::move(p)){}
public:
    static std::optional<IncrementalSourceInventory> build(std::string definition,std::string validators,
        std::vector<std::string> profiles,bool complete,bool ambiguous,const IncrementalDigest& digest,std::stop_token stop={}){
        auto m=incremental_source_membership(std::move(definition),std::move(validators),profiles,complete,ambiguous,digest,stop);
        if(!m||stop.stop_requested())return {};
        std::sort(profiles.begin(),profiles.end());if(stop.stop_requested())return {};
        return IncrementalSourceInventory{std::move(*m),std::move(profiles)};
    }
    const IncrementalSourceMembership& membership()const noexcept{return membership_;}
    bool contains(const std::string& profile)const{return std::binary_search(profiles_.begin(),profiles_.end(),profile);}
};
// Exact scoped validator actually sent with the 304 plus independent recomputation
// from the complete prior inventory. A stale/unavailable source never uses this path.
inline bool incremental_source_304(const IncrementalSourceMembership& prior,
    const IncrementalSourceMembership& recomputed,std::string_view sent_validator,bool actual_304,bool cancelled){
    return actual_304&&!cancelled&&prior.valid()&&recomputed.valid()&&!prior.validators.empty()&&
        prior==recomputed&&sent_validator==prior.validators;
}
inline std::string incremental_provenance(std::string_view selected_scope,
    const std::map<std::string,IncrementalSourceMembership>& sources,const IncrementalDigest& digest){
    if(!incremental_sha(selected_scope)||sources.empty()||sources.size()>16)return {};
    std::string canonical="source-provenance-v1";incremental_frame(canonical,selected_scope);
    for(const auto& [id,source]:sources){if(id.empty()||id.size()>80||!source.valid())return {};incremental_frame(canonical,id);incremental_frame(canonical,source.definition);incremental_frame(canonical,source.content);}
    return incremental_digest(digest,canonical);
}
inline std::string incremental_row_provenance(const std::string& profile,std::string_view selected_scope,
    const std::vector<std::string>& row_sources,const std::map<std::string,IncrementalSourceInventory>& inventories,const IncrementalDigest& digest){
    if(!incremental_sha(profile)||row_sources.empty()||row_sources.size()>16)return {};
    std::map<std::string,IncrementalSourceMembership> memberships;
    for(const auto& id:row_sources){
        auto found=inventories.find(id);if(found==inventories.end()||!found->second.contains(profile)||!memberships.emplace(id,found->second.membership()).second)return {};
    }
    return incremental_provenance(selected_scope,memberships,digest);
}
// Caller must supply exact full policy/calibration fingerprints; no raw URL or
// secret is serialized. Changes in parser/probe version, transport, target(s),
// expected status/marker, independent controls, timeouts or preflight invalidate.
struct IncrementalCriteria{
    std::string target_policy,control_policy,transport_policy,timeouts,semantics;
};
inline std::string incremental_criteria(const IncrementalCriteria& value,const IncrementalDigest& digest){
    std::string canonical="source-scan-criteria-v1";
    for(const auto* h:{&value.target_policy,&value.control_policy,&value.transport_policy,&value.timeouts,&value.semantics}){
        if(!incremental_sha(*h))return {};incremental_frame(canonical,*h);
    }
    return incremental_digest(digest,canonical);
}
struct IncrementalCandidate{std::string profile,provenance;std::optional<SourceScanReceipt> receipt;};
struct IncrementalPlan{
    std::vector<std::size_t> indexes;
    std::size_t untested=0,due_working=0,deferred_due=0,fresh_working=0,manual_nonworking=0;
    bool valid=false,cancelled=false;
};
inline IncrementalPlan incremental_scan_plan(const std::vector<IncrementalCandidate>& rows,
    std::string_view network,std::string_view criteria,std::int64_t now,std::int64_t observed_floor,bool clock_trusted,std::stop_token stop={}){
    auto aborted=[](bool cancelled){IncrementalPlan p;p.cancelled=cancelled;return p;};
    if(stop.stop_requested())return aborted(true);
    if(rows.size()>incremental_source_cap)return aborted(false);
    const bool scope=incremental_sha(network)&&incremental_sha(criteria);
    bool clock=clock_trusted&&incremental_utc(now)&&(observed_floor==0||(incremental_utc(observed_floor)&&now>=observed_floor));
    // A structurally valid future receipt in this exact scope is evidence of a
    // clock rollback/untrusted wall clock. Never skip any candidate in this run.
    if(clock)for(const auto& r:rows){if(stop.stop_requested())return aborted(true);if(r.receipt&&r.receipt->valid()&&r.receipt->profile==r.profile&&r.receipt->provenance==r.provenance&&r.receipt->network==network&&r.receipt->criteria==criteria&&r.receipt->measured_utc>now){clock=false;break;}}
    std::map<std::string,std::size_t> multiplicity;
    for(const auto& r:rows){if(stop.stop_requested())return aborted(true);if(incremental_sha(r.profile))++multiplicity[r.profile];}
    IncrementalPlan out;std::vector<std::pair<std::int64_t,std::size_t>> due;
    for(std::size_t i=0;i<rows.size();++i){
        if(stop.stop_requested())return aborted(true);const auto& r=rows[i];const auto& receipt=r.receipt;
        bool exact=scope&&clock&&incremental_sha(r.profile)&&incremental_sha(r.provenance)&&multiplicity[r.profile]==1&&receipt&&receipt->valid()&&receipt->profile==r.profile&&receipt->provenance==r.provenance&&receipt->network==network&&receipt->criteria==criteria&&receipt->measured_utc<=now;
        if(!exact){out.indexes.push_back(i);++out.untested;}
        else if(receipt->measured==IncrementalMeasured::nonworking)++out.manual_nonworking;
        else if(now-receipt->measured_utc>=incremental_working_due_seconds)due.emplace_back(receipt->measured_utc,i);
        else ++out.fresh_working;
    }
    std::sort(due.begin(),due.end());out.due_working=std::min(due.size(),incremental_due_cap);out.deferred_due=due.size()-out.due_working;
    for(std::size_t i=0;i<out.due_working;++i)out.indexes.push_back(due[i].second);
    if(stop.stop_requested())return aborted(true);out.valid=true;return out;
}
}
