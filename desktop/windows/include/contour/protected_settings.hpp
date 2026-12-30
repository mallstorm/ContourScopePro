#pragma once
#include "store.hpp"
namespace contour {
// Current-user DPAPI, stored in SQLite as encrypted hex. No plaintext fallback.
// Raw encrypted value helpers for atomic compare-and-set (no plaintext fallback).
std::string encrypt_protected_json(const Json& value);
Json decrypt_protected_json(const std::string& encrypted);
Json read_protected_setting(const Store& store,const std::string& key);
void write_protected_setting(Store& store,const std::string& key,const Json& value);
}
