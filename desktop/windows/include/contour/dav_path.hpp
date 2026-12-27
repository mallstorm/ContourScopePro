#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
struct DavEntry {std::string path,name;bool directory=false;std::optional<std::uint64_t> bytes;std::string etag;};
std::string dav_path(std::string_view encoded,bool directory);
std::string dav_child(std::string_view directory,std::string_view raw_name,bool child_directory);
std::string dav_parent(std::string_view root,std::string_view directory);
std::string dav_display_name(std::string_view path);
bool dav_under_root(std::string_view root,std::string_view path);
std::optional<std::string> dav_immediate_child(std::string_view directory,std::string_view path,bool is_directory);
std::string dav_basic_token(std::string_view user,std::string_view password);
}
