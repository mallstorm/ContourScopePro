#pragma once
#include "contour/browser_win.hpp"
#include "contour/store.hpp"
#include <optional>
#include <vector>
namespace contour {
// Contour's opt-in ledger records SITE ORIGINS ONLY, not page URLs or titles.
// Private modes never read/write the ledger. Existing WebView2 profile is separate.
struct BrowserSiteEntry {std::string origin,seen;};
struct BrowserSiteLedger {bool history_enabled=false;std::vector<BrowserSiteEntry> history,favorites;};
std::optional<std::string> browser_ledger_origin(BrowserMode mode,const std::string& address);
BrowserSiteLedger read_browser_ledger(const Store& store);
void set_browser_history_enabled(Store& store,bool enabled);
bool record_browser_visit(Store& store,const BrowserSnapshot& completed);
bool save_browser_favorite(Store& store,const BrowserSnapshot& completed);
bool remove_browser_favorite(Store& store,const std::string& origin);
void clear_browser_history(Store& store);
// Explicit ordinary page bookmarks, separate from origin history/favorites and the WebView2 profile.
// No query, fragment, credentials or title; caller must preview the exact proposed URL before saving.
struct BrowserPageBookmarkCandidate{std::string url;bool removed_query_fragment=false;};
struct BrowserPageBookmark{std::string url,saved;};
std::optional<BrowserPageBookmarkCandidate> browser_page_bookmark_candidate(BrowserMode mode,const std::string& actual_source);
std::vector<BrowserPageBookmark> read_browser_page_bookmarks(const Store& store);
bool save_browser_page_bookmark(Store& store,const BrowserPageSource& completed,const std::string& explicitly_approved_url);
bool remove_browser_page_bookmark(Store& store,const std::string& url);
}
