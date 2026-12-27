#pragma once
#include "platform.hpp"
#include "seo.hpp"
namespace contour {
struct SeoCrawlOptions {Url root;unsigned max_pages=25,max_depth=3;std::string route_context;};
Report crawl_site(const SeoCrawlOptions&,std::stop_token={},Progress={});
}
