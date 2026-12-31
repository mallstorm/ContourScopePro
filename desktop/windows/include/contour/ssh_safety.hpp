#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
namespace contour {
std::string ssh_fingerprint(std::span<const std::uint8_t> sha256);
bool ssh_pin_valid(std::string_view pin);
bool ssh_pin_matches(std::string_view expected,std::string_view actual);
// Raw approved SHA256, not a string or a newly trusted key; missing is denial.
inline bool ssh_scoped_hash_matches(std::span<const std::uint8_t> expected,std::span<const std::uint8_t> current)noexcept{
    if(expected.size()!=32||current.size()!=32)return false;
    unsigned different=0;for(std::size_t i=0;i<32;++i)different|=expected[i]^current[i];return different==0;
}
std::string ssh_path(std::string_view path);
std::string ssh_child(std::string_view directory,std::string_view name);
std::string ssh_parent(std::string_view root,std::string_view path);
bool ssh_under_root(std::string_view root,std::string_view path);
bool ssh_safe_name(std::string_view name);
std::string ssh_display_text(std::string_view text,std::size_t limit=1024*1024);
}
