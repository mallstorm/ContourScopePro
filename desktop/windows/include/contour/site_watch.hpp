#pragma once
#include "contour/domain.hpp"
namespace contour {
struct WatchSample {
    std::int64_t time{};
    int http_code{};
    PageStatus verdict=PageStatus::no_http;
    std::int64_t elapsed_ms{};
    std::optional<int> cert_days;
    std::string content_hash;
    std::string detail;
    std::optional<int> expected_code;
};
struct SiteWatch {
    std::string target;
    SiteRule rule;
    int interval_minutes=720;
    bool enabled=true,watch_content=false,reset_baseline=false;
    std::int64_t last_attempt=0,last_cert_alert_day=-1;
    std::string last_content_hash;
    std::vector<WatchSample> history;
};
enum class WatchNotice { unavailable,recovered,certificate,content_changed };
std::string validate_watch_target(const std::string&);
bool valid_watch_interval(int);
// Configuration identity excludes attempt timestamps/results; a history update does not stale an unchanged editor.
bool same_watch_configuration(const SiteWatch& a,const SiteWatch& b) noexcept;
std::int64_t watch_now();
Json site_watches_json(const std::vector<SiteWatch>&);
std::vector<SiteWatch> site_watches_from_json(const Json&);
std::optional<std::size_t> next_site_watch(const std::vector<SiteWatch>&,std::int64_t now);
std::vector<WatchNotice> record_watch_sample(SiteWatch&,const WatchSample&);
std::string watch_status_label(PageStatus);
}
