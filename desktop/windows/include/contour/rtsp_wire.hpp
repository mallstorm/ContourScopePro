#pragma once
#include "contour/device_links.hpp"
#include "contour/rtp_g711.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <variant>
#include <vector>
#include <span>
namespace contour::rtsp {
using Bytes=std::vector<std::uint8_t>;
struct Response{unsigned status=0,cseq=0;std::map<std::string,std::string> headers;std::string body;};
struct Interleaved{std::uint8_t channel=0;Bytes payload;};
using Frame=std::variant<Response,Interleaved>;
class Reader{
    Bytes pending_;bool sensitive_=false;
    void consume(std::size_t);
public:
    explicit Reader(bool sensitive=false);
    ~Reader();
    void clear()noexcept;
    void feed(std::span<const std::uint8_t>);
    std::optional<Frame> next();
};
struct Uri{std::string host,target;unsigned short port=554;std::string string()const;};
Uri parse_uri(std::string_view);
Uri resolve(const Uri&,std::string_view);
// Selected local RTSP path: same explicit grammar as Android, no query,
// percent escapes, traversal, credentials, or guessed path.
bool scoped_path(std::string_view)noexcept;
Uri resolve_scoped(const Uri&,std::string_view);

enum class VideoCodec{h264,h265};
struct VideoTrack{Uri control,aggregate;unsigned payload_type=0;unsigned mode=0;Bytes sps,pps; VideoCodec codec=VideoCodec::h264; Bytes vps;};
VideoTrack parse_sdp(const Uri& base,std::string_view sdp);
VideoTrack parse_scoped_h264_sdp(const Uri& base,std::string_view sdp);
// Explicit wire-only HEVC selection. Existing playback calls the H264 overload.
VideoTrack parse_sdp(const Uri& base,std::string_view sdp,VideoCodec codec);
// Wire-only explicit selection; no production SETUP or device access.
struct AudioTrack{const Uri control,aggregate;const unsigned payload_type;const rtp::G711Law law;};
AudioTrack parse_g711_sdp(const Uri& base,std::string_view sdp,rtp::G711Law law,VideoCodec video_codec);
enum class TrackChannels{video,audio};
std::string session_id(std::string_view value);
bool transport_tcp(std::string_view value);
bool transport_tcp(std::string_view value,TrackChannels channels);
}
