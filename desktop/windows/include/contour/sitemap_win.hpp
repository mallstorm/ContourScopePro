#pragma once
#include <string>
#include <vector>
namespace contour {
struct SitemapDocument {bool index=false;std::vector<std::string> locations;};
SitemapDocument parse_sitemap_xml(const std::string& xml);
}
