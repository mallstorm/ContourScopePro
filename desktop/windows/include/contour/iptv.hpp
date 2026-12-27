#pragma once
#include "domain.hpp"
#include <string_view>
namespace contour {
struct TvChannel {std::string name,group,id,url;};
struct TvProgram {std::string channel,title;std::int64_t start{},end{};};
struct Guide {std::vector<TvProgram> programs;std::size_t skipped{};};
Json tv_program_json(const TvProgram& program);
TvProgram tv_program_from_json(const Json& value);
std::int64_t xmltv_time(std::string_view input);
const TvProgram* current_program(const std::vector<TvProgram>& programs,std::string_view channel,std::int64_t now);
struct Playlist {std::vector<TvChannel> channels;std::size_t skipped{};};
std::string validate_stream_url(const std::string& input);
Playlist parse_m3u(const std::string& body);
Json channel_list_json(const std::vector<TvChannel>& channels);
std::vector<TvChannel> channel_list_from_json(const Json& value);
}
