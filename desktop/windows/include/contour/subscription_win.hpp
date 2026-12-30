#pragma once
#include "subscription.hpp"
#include "contour/source_incremental.hpp"
#include "iptv.hpp"
#include "store.hpp"
#include <stop_token>
namespace contour {
static_assert(incremental_source_cap==source_total_entries&&incremental_membership_cap==source_list_entries);
struct SourceCacheRow {std::string uri,source,source_id;std::string measured_at;std::string previous_state;long long previous_https_ms=0;std::vector<std::string> source_ids;std::optional<SourceScanReceipt> scan_receipt;};
struct SourceCacheRevision {std::optional<std::string> raw;bool operator==(const SourceCacheRevision&)const=default;};
struct SourceCache {std::string fetched_at;std::vector<SourceCacheRow> rows;Json source_states=Json::object();SourceCacheRevision revision;};
SourceCache load_source_cache(const Store& store,std::stop_token stop={});
SourceCacheRevision source_cache_revision(const Store& store);
// Write inactive DPAPI chunks first, then publish the manifest; old cache survives an interrupted write.
void save_source_cache(Store& store,const SourceCache& cache,std::stop_token stop={},const std::function<bool()>& commit_guard={},const SourceCacheRevision* expected_revision=nullptr);
// Metadata stays in the already-encrypted per-source state. No raw membership,
// URI or validator is added to the receipt. Reopen recomputes from actual rows.
std::optional<IncrementalSourceInventory> source_state_record_membership(Json& state,std::string definition,
    std::vector<std::string> canonical_ids,bool complete,bool ambiguous,const IncrementalDigest& digest,std::stop_token stop={});
std::optional<IncrementalSourceInventory> source_state_reopen_membership(const Json& state,std::string_view definition,
    std::vector<std::string> canonical_ids,const IncrementalDigest& digest,std::stop_token stop={});
std::optional<IncrementalSourceInventory> source_cache_reopen_membership(const SourceCache& cache,const std::string& id,
    std::string_view definition,const IncrementalDigest& digest,std::stop_token stop={});
Json install_dns_registry(const std::filesystem::path& target,const std::string& body,std::stop_token stop={});
Json refresh_dns_registry(const std::filesystem::path& target,std::stop_token stop={});
struct SourceFetchValidators {std::string etag,last_modified;};
struct SourceFetchResult {SubscriptionPlan plan;SourceFetchValidators validators;bool unchanged=false;};
SourceFetchResult download_source_conditional(const std::string& url,const std::string& protocol,const SourceFetchValidators& validators,std::stop_token stop={});
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop={});
struct GuideCache {Guide guide;std::string source_url,updated_at;};
GuideCache load_guide_cache(const Store& store);
void save_guide_cache(Store& store,const GuideCache& cache);
std::string download_xmltv_body(const std::string& url,std::stop_token stop={});
Playlist download_iptv_playlist(const std::string& url,std::stop_token stop={});
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop={});
}
