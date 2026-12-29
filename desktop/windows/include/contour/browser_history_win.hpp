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
}
