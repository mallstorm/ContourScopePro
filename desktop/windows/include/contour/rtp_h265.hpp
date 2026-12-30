#pragma once
#include "contour/rtp_h264.hpp"
namespace contour::rtp {
// Deliberately conservative single-layer Main8, one fixed VPS/SPS/PPS chain.
// This is a wire/resource gate, not a full HEVC decoder or conformance validator.
struct HevcParameters {
    unsigned width=0,height=0,display_width=0,display_height=0;
    unsigned vps_id=0,sps_id=0,pps_id=0;
};
std::optional<HevcParameters> hevc_parameters(std::span<const std::uint8_t> vps,
    std::span<const std::uint8_t> sps,std::span<const std::uint8_t> pps);
class H265 {
    std::uint8_t payload_type_;
    Bytes vps_,sps_,pps_;
    HevcParameters info_{};
    std::optional<std::uint32_t> ssrc_,timestamp_;
    std::optional<std::uint16_t> expected_;
    Bytes au_,fu_;
    unsigned nals_=0,lost_=0,sets_=0,slice_type_=0;
    bool idr_=false,vcl_=false,need_idr_=true,drop_=false,closed_=false;
    void clear_unit();
    void lose();
    bool append(std::span<const std::uint8_t>);
public:
    H265(std::uint8_t payload_type,Bytes vps,Bytes sps,Bytes pps);
    std::optional<AccessUnit> feed(std::span<const std::uint8_t>);
    void discontinuity(){lose();}
    unsigned lost() const{return lost_;}
};
}
