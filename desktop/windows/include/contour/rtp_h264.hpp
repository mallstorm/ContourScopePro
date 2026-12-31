#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include <optional>
namespace contour::rtp {
using Bytes=std::vector<std::uint8_t>;
struct Packet{std::uint8_t type=0;bool marker=false;std::uint16_t seq=0;std::uint32_t timestamp=0,ssrc=0;std::span<const std::uint8_t> payload;};
std::optional<Packet> parse(std::span<const std::uint8_t>);
struct AccessUnit{Bytes annexb;std::uint32_t timestamp=0;bool idr=false;};
class H264 {
    std::uint8_t payload_type_;
    std::optional<std::uint32_t> ssrc_,timestamp_;
    std::optional<std::uint16_t> expected_;
    Bytes au_,fu_,sps_,pps_,pending_sps_,pending_pps_;
    bool idr_=false,vcl_=false,has_sps_=false,has_pps_=false,need_idr_=true,drop_timestamp_=false;
    unsigned lost_=0;bool sensitive_=false;
    void clear(Bytes&)noexcept;
    void clear_unit();
    void lose();
    bool append_nal(std::span<const std::uint8_t>);
public:
    explicit H264(std::uint8_t payload_type,bool sensitive=false);
    ~H264();
    void parameter_sets(std::span<const std::uint8_t> sps,std::span<const std::uint8_t> pps);
    std::optional<AccessUnit> feed(std::span<const std::uint8_t>);
    unsigned lost()const{return lost_;}
    void discontinuity(){lose();}
};
}
