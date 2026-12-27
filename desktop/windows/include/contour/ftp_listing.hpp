#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
enum class FtpSecurity {plain,explicit_tls,implicit_tls};
struct FtpEntry{std::string name,path;bool directory=false;std::optional<std::uint64_t> bytes;};
struct FtpListing{std::string directory;std::vector<FtpEntry> entries;unsigned skipped=0,ambiguous=0;bool mlsd=false;};
std::string ftp_encoded_path(std::string_view path,bool directory);
std::string ftp_relative_command_path(std::string_view path);
FtpListing parse_ftp_listing(std::string_view body,std::string directory,bool mlsd);
}
