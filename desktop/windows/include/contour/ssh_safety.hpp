#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
namespace contour {
std::string ssh_fingerprint(std::span<const std::uint8_t> sha256);
bool ssh_pin_valid(std::string_view pin);
bool ssh_pin_matches(std::string_view expected,std::string_view actual);
std::string ssh_path(std::string_view path);
std::string ssh_child(std::string_view directory,std::string_view name);
std::string ssh_parent(std::string_view root,std::string_view path);
bool ssh_under_root(std::string_view root,std::string_view path);
bool ssh_safe_name(std::string_view name);
std::string ssh_display_text(std::string_view text,std::size_t limit=1024*1024);
}
