#pragma once
#include "subscription.hpp"
#include "iptv.hpp"
#include "store.hpp"
#include <stop_token>
namespace contour {
struct SourceCacheRow {std::string uri,source;};
struct SourceCache {std::string fetched_at;std::vector<SourceCacheRow> rows;};
SourceCache load_source_cache(const Store& store);
// Write inactive DPAPI chunks first, then publish the manifest; old cache survives an interrupted write.
void save_source_cache(Store& store,const SourceCache& cache);
Json install_dns_registry(const std::filesystem::path& target,const std::string& body,std::stop_token stop={});
Json refresh_dns_registry(const std::filesystem::path& target,std::stop_token stop={});
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop={});
struct GuideCache {Guide guide;std::string source_url,updated_at;};
GuideCache load_guide_cache(const Store& store);
void save_guide_cache(Store& store,const GuideCache& cache);
std::string download_xmltv_body(const std::string& url,std::stop_token stop={});
Playlist download_iptv_playlist(const std::string& url,std::stop_token stop={});
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop={});
}
