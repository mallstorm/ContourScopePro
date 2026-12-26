#pragma once
#include "subscription.hpp"
#include "store.hpp"
#include <stop_token>
namespace contour {
struct SourceCacheRow {std::string uri,source;};
struct SourceCache {std::string fetched_at;std::vector<SourceCacheRow> rows;};
SourceCache load_source_cache(const Store& store);
// Write inactive DPAPI chunks first, then publish the manifest; old cache survives an interrupted write.
void save_source_cache(Store& store,const SourceCache& cache);
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop={});
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop={});
}
