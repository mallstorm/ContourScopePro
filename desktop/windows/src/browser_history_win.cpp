#include "contour/browser_history_win.hpp"
#include "contour/protected_settings.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
constexpr char ledger_key[]="browser-site-ledger-dpapi-v1";
constexpr std::size_t history_limit=100,favorite_limit=50;
bool private_suffix(const std::string& host,const std::string& suffix){return host==suffix||host==suffix+"."||host.ends_with("."+suffix)||host.ends_with("."+suffix+".");}
void read_entries(const Json& raw,std::vector<BrowserSiteEntry>& out,std::size_t limit){
    if(!raw.is_array()||raw.size()>limit)throw std::runtime_error("Недействительное хранилище сайтов");
    for(const auto& entry:raw){
        if(!entry.is_object()||!entry.contains("origin")||!entry.contains("seen")||!entry["origin"].is_string()||!entry["seen"].is_string())throw std::runtime_error("Недействительная запись сайта");
        auto origin=entry["origin"].get<std::string>(),seen=entry["seen"].get<std::string>();auto canonical=browser_ledger_origin(BrowserMode::web,origin);
        if(!canonical||*canonical!=origin||seen.empty()||seen.size()>40||std::any_of(out.begin(),out.end(),[&](const auto& item){return item.origin==origin;}))throw std::runtime_error("Недействительная запись сайта");
        out.push_back({std::move(origin),std::move(seen)});
    }
}
void write_ledger(Store& store,const BrowserSiteLedger& ledger){
    auto entries=[](const auto& rows){Json out=Json::array();for(const auto& item:rows)out.push_back({{"origin",item.origin},{"seen",item.seen}});return out;};
    write_protected_setting(store,ledger_key,Json{{"history_enabled",ledger.history_enabled},{"history",entries(ledger.history)},{"favorites",entries(ledger.favorites)}});
}
std::optional<std::string> completed_origin(const BrowserSnapshot& s){
    if(s.mode!=BrowserMode::web||s.phase!=BrowserPhase::ready||!s.completed_navigation||s.http_code<200||s.http_code>=400)return {};
    return browser_ledger_origin(s.mode,s.address);
}
void upsert(std::vector<BrowserSiteEntry>& rows,const std::string& origin,std::size_t limit){
    std::erase_if(rows,[&](const auto& entry){return entry.origin==origin;});
    rows.insert(rows.begin(),{origin,utc_now()});if(rows.size()>limit)rows.resize(limit);
}
}
std::optional<std::string> browser_ledger_origin(BrowserMode mode,const std::string& address){
    if(mode!=BrowserMode::web)return {};
    try{const auto url=Url::parse(address);if(url.host.size()>253||private_suffix(url.host,"onion")||private_suffix(url.host,"i2p"))return {};return url.origin();}catch(...){return {};}
}
BrowserSiteLedger read_browser_ledger(const Store& store){
    auto raw=read_protected_setting(store,ledger_key);BrowserSiteLedger result;if(raw.is_array()&&raw.empty())return result;
    if(!raw.is_object()||!raw.contains("history_enabled")||!raw["history_enabled"].is_boolean()||!raw.contains("history")||!raw.contains("favorites"))throw std::runtime_error("Недействительное хранилище сайтов");
    result.history_enabled=raw["history_enabled"].get<bool>();read_entries(raw["history"],result.history,history_limit);read_entries(raw["favorites"],result.favorites,favorite_limit);return result;
}
void set_browser_history_enabled(Store& store,bool enabled){auto ledger=read_browser_ledger(store);if(ledger.history_enabled==enabled)return;ledger.history_enabled=enabled;write_ledger(store,ledger);}
bool record_browser_visit(Store& store,const BrowserSnapshot& completed){
    auto origin=completed_origin(completed);if(!origin)return false;auto ledger=read_browser_ledger(store);if(!ledger.history_enabled)return false;upsert(ledger.history,*origin,history_limit);write_ledger(store,ledger);return true;
}
bool save_browser_favorite(Store& store,const BrowserSnapshot& completed){
    auto origin=completed_origin(completed);if(!origin)return false;auto ledger=read_browser_ledger(store);upsert(ledger.favorites,*origin,favorite_limit);write_ledger(store,ledger);return true;
}
bool remove_browser_favorite(Store& store,const std::string& origin){
    auto canonical=browser_ledger_origin(BrowserMode::web,origin);if(!canonical||*canonical!=origin)return false;auto ledger=read_browser_ledger(store);const auto n=ledger.favorites.size();std::erase_if(ledger.favorites,[&](const auto& entry){return entry.origin==origin;});if(n==ledger.favorites.size())return false;write_ledger(store,ledger);return true;
}
void clear_browser_history(Store& store){auto ledger=read_browser_ledger(store);if(ledger.history.empty())return;ledger.history.clear();write_ledger(store,ledger);}
}
