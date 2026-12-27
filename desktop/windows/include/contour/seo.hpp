#pragma once
#include "domain.hpp"
#include <string_view>
namespace contour {
struct SeoPage {
    std::string title,description,canonical,robots,language,viewport,base_href;
    std::size_t h1{},h2{},images{},missing_alt{},links_seen{};
    std::vector<std::string> links;
    bool parsed=false;
};
SeoPage inspect_html(std::string_view html);
// Static-text normalization for monitoring (no JS/rendering); empty if no valid text.
std::string normalized_page_text(std::string_view body,bool html);
std::vector<Fact> seo_facts(const SeoPage& page,const Url& url);
std::optional<Url> same_origin_link(const Url& from,std::string_view href);
struct RobotsRule {std::string pattern;bool allow{};};
struct RobotsPolicy {
    std::vector<RobotsRule> rules;
    std::vector<std::string> sitemap_urls;
    bool allow_all=false,deny_all=false;
    bool allowed(const Url& url)const;
};
RobotsPolicy parse_robots(std::string_view body);
}
