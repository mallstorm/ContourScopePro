#pragma once
#include "contour/domain.hpp"
#include <span>
#include <string_view>
#include <utility>
namespace contour {
constexpr std::size_t stream_probe_limit=262144;
struct HlsVariant {std::string reference,resolution,codecs;std::uint64_t bandwidth{};};
struct HlsSegment {std::string reference;double duration{};bool encrypted=false,byte_range=false,gap=false,has_map=false;};
struct HlsManifest {
    std::vector<HlsVariant> variants;
    std::vector<HlsSegment> segments;
    bool master=false,live=true,encrypted=false,has_parts=false,external_audio=false;
    std::uint64_t sequence=0;
};
HlsManifest parse_hls_manifest(const std::string& text);
std::optional<Url> same_origin_stream_ref(const Url& from,std::string_view reference);
std::pair<std::string,std::string> hls_codec_names(std::string codecs);
struct TsStreamInfo {bool sync=false,pat=false,pmt=false;std::string video,audio,service;};
TsStreamInfo inspect_ts(std::span<const unsigned char> data);
std::string stream_sample_container(std::span<const unsigned char> data);
enum class StreamProbeState { sample,manifest,encrypted,auth,denied,unavailable,invalid,cancelled };
struct StreamProbe {
    StreamProbeState state=StreamProbeState::unavailable;
    std::string detail,container,video,audio,resolution,service,mime,route;
    int http_code=0;
    std::int64_t start_ms=0,headers_ms=0,read_ms=0;
    std::uint64_t bitrate_kbps=0,speed_kbps=0,bytes=0;
    std::size_t variants=0,segments=0,redirects=0;
    bool live=false,encrypted=false,slow=false;
    std::vector<std::string> steps;
};
std::string stream_probe_state_name(StreamProbeState state);
#ifdef _WIN32
StreamProbe probe_stream(const Url& url,std::string route,std::stop_token stop={});
#endif
}
