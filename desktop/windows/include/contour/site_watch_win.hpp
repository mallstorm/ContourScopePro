#pragma once
#include "contour/site_watch.hpp"
namespace contour {
// No third-party lookup: the exact configured HTTP(S) origin, bounded redirects and no auth.
std::optional<WatchSample> probe_site_watch(const SiteWatch&,std::stop_token={});
}
