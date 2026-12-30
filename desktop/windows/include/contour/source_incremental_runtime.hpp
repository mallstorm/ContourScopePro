#pragma once
#include "source_incremental.hpp"
#include "scanner_rating_win.hpp"
#include <chrono>
#include <limits>
namespace contour {
struct IncrementalKnownRow {std::string profile;std::vector<std::string> sources;std::optional<SourceScanReceipt> receipt;};
struct IncrementalRunBasis {
    std::string registry,selected,network,criteria;
    std::uint64_t route_epoch=0,selection_epoch=0,row_revision=0;
    std::int64_t start_utc=0;std::chrono::steady_clock::time_point start_monotonic{};
    bool complete=false,manifest_captured=false;
    std::optional<std::string> raw_manifest;
    std::vector<IncrementalCandidate> candidates;
    bool clock_ok(std::int64_t now,std::chrono::steady_clock::time_point monotonic)const{
        if(!incremental_utc(start_utc)||!incremental_utc(now)||now<start_utc||monotonic<start_monotonic)return false;
        const auto elapsed=std::chrono::duration_cast<std::chrono::seconds>(monotonic-start_monotonic).count();
        const auto wall=now-start_utc;return wall>=elapsed-5&&wall<=elapsed+5;
    }
    bool scope_current(std::string_view registry_now,std::string_view network_now,std::string_view criteria_now,
        std::uint64_t route_now,std::uint64_t selection_now,std::uint64_t revision_now,
        std::int64_t now,std::chrono::steady_clock::time_point monotonic)const{
        return incremental_sha(registry)&&registry==registry_now&&incremental_sha(network)&&network==network_now&&
            incremental_sha(criteria)&&criteria==criteria_now&&route_epoch==route_now&&selection_epoch==selection_now&&row_revision==revision_now&&clock_ok(now,monotonic);
    }
};
inline std::int64_t incremental_now_utc(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
inline bool build_incremental_candidates(IncrementalRunBasis& basis,
    const std::map<std::string,std::string>& definitions,const std::map<std::string,IncrementalSourceInventory>& inventories,
    const std::vector<IncrementalKnownRow>& rows,const IncrementalDigest& digest,std::stop_token stop={}){
    basis.candidates.clear();basis.complete=false;basis.selected=incremental_selected_scope(basis.registry,definitions,digest);
    if(stop.stop_requested()||rows.size()>incremental_source_cap)return false;
    bool complete=incremental_sha(basis.selected)&&!definitions.empty()&&definitions.size()==inventories.size();
    if(complete)for(const auto& [id,definition]:definitions){auto at=inventories.find(id);if(at==inventories.end()||at->second.membership().definition!=definition){complete=false;break;}}
    std::map<std::string,std::size_t> multiplicity;
    for(const auto& row:rows){if(stop.stop_requested())return false;if(incremental_sha(row.profile))++multiplicity[row.profile];}
    std::vector<IncrementalCandidate> candidates;candidates.reserve(rows.size());
    for(const auto& row:rows){
        if(stop.stop_requested())return false;
        auto provenance=complete&&multiplicity[row.profile]==1?incremental_row_provenance(row.profile,basis.selected,row.sources,inventories,digest):std::string{};
        candidates.push_back({row.profile,std::move(provenance),row.receipt});
    }
    if(stop.stop_requested())return false;
    basis.complete=complete;basis.candidates=std::move(candidates);return true;
}
inline IncrementalPlan build_incremental_plan(const IncrementalRunBasis& basis,std::int64_t now,
    std::chrono::steady_clock::time_point monotonic,std::stop_token stop={}){
    std::int64_t floor=0;for(const auto& row:basis.candidates){
        if(stop.stop_requested()){IncrementalPlan p;p.cancelled=true;return p;}
        if(row.receipt&&row.receipt->valid()&&row.receipt->profile==row.profile&&row.receipt->provenance==row.provenance&&
            row.receipt->network==basis.network&&row.receipt->criteria==basis.criteria)floor=std::max(floor,row.receipt->measured_utc);
    }
    return incremental_scan_plan(basis.candidates,basis.network,basis.criteria,now,floor,basis.clock_ok(now,monotonic),stop);
}
struct IncrementalOutcome {std::size_t index=0;std::string profile;std::optional<SourceScanReceipt> receipt;};
// Stage actual authenticated measurement evidence, never publish before full
// independent controls, exact scope and successful cache commit.
inline IncrementalOutcome incremental_actual_observation(const IncrementalRunBasis& basis,std::size_t index,
    const ProfileHealth& health,bool remote_tcp_failure,std::int64_t measured_utc){
    IncrementalOutcome out;out.index=index;if(index>=basis.candidates.size())return out;
    const auto& row=basis.candidates[index];out.profile=row.profile;
    if(!basis.complete||!incremental_sha(row.profile)||!incremental_sha(row.provenance))return out;
    auto sample=scanner_rating_observation(health,true,remote_tcp_failure);
    if(!sample)return out;
    SourceScanReceipt r{row.profile,row.provenance,basis.network,basis.criteria,measured_utc,*sample>=0?IncrementalMeasured::working:IncrementalMeasured::nonworking};
    if(r.valid())out.receipt=std::move(r);return out;
}
// Exact observed guard, one outcome per attempted original index, no stale result.
inline bool incremental_receipts_publishable(const IncrementalRunBasis& basis,const std::vector<std::size_t>& attempted,
    const std::vector<IncrementalOutcome>& outcomes,const ScannerRatingScope& rating,
    std::string_view observed,const ScanControl& before,const ScanControl& after,bool unchanged,bool complete,bool cancelled,std::int64_t commit_utc){
    if(!basis.complete||basis.network!=rating.network||!scanner_rating_commit_allowed(rating,std::string(observed),before,after,unchanged,complete,cancelled)||
        attempted.size()!=outcomes.size())return false;
    std::set<std::size_t> expected(attempted.begin(),attempted.end());if(expected.size()!=attempted.size())return false;
    for(const auto& out:outcomes){
        if(out.index>=basis.candidates.size()||!expected.erase(out.index))return false;
        const auto& row=basis.candidates[out.index];if(out.profile!=row.profile)return false;
        if(out.receipt&&(!out.receipt->valid()||out.receipt->profile!=row.profile||out.receipt->provenance!=row.provenance||
            out.receipt->network!=basis.network||out.receipt->criteria!=basis.criteria||out.receipt->measured_utc<basis.start_utc||out.receipt->measured_utc>commit_utc))return false;
    }
    return expected.empty();
}
}
