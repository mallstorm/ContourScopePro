#pragma once
#include "domain.hpp"
#include <string_view>
#include <span>
namespace contour {
struct TvChannel {std::string name,group,id,url,catchup,catchup_source;unsigned catchup_days=0;};
struct TvProgram {std::string channel,title;std::int64_t start{},end{};};
struct Guide {std::vector<TvProgram> programs;std::size_t skipped{};};
Json tv_program_json(const TvProgram& program);
TvProgram tv_program_from_json(const Json& value);
std::int64_t xmltv_time(std::string_view input);
const TvProgram* current_program(const std::vector<TvProgram>& programs,std::string_view channel,std::int64_t now);
struct Playlist {std::vector<TvChannel> channels;std::size_t skipped{};};
bool supports_archive(const TvChannel& channel);
std::optional<std::string> archive_url(const TvChannel& channel,std::int64_t start,std::int64_t end,std::int64_t now);
const TvProgram* last_past_program(const std::vector<TvProgram>& programs,std::string_view channel,std::int64_t now);
struct MulticastEndpoint {bool rtp=false;std::string group;unsigned short port=0;std::string string()const;};
MulticastEndpoint parse_multicast_url(const std::string& input);
std::vector<MulticastEndpoint> multicast_range(const std::string& cidr,unsigned short port,bool rtp);
std::string validate_udpxy(const std::string& base);
std::string playback_url(const std::string& source,const std::string& udpxy);
std::span<const unsigned char> multicast_ts_payload(std::span<const unsigned char> packet,bool rtp);
std::string validate_stream_url(const std::string& input);
Playlist parse_m3u(const std::string& body);
Json channel_list_json(const std::vector<TvChannel>& channels);
std::vector<TvChannel> channel_list_from_json(const Json& value);
}
