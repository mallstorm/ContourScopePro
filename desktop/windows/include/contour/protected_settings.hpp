#pragma once
#include "store.hpp"
namespace contour {
// Current-user DPAPI, stored in SQLite as encrypted hex. No plaintext fallback.
Json read_protected_setting(const Store& store,const std::string& key);
void write_protected_setting(Store& store,const std::string& key,const Json& value);
}
