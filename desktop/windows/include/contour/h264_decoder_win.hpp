#pragma once
#include "contour/rtp_h264.hpp"
#include "contour/video_pixels.hpp"
#include <memory>
#include <stdexcept>
namespace contour {
struct DecoderUnavailable:std::runtime_error{using std::runtime_error::runtime_error;};
class H264Decoder {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    explicit H264Decoder(bool sensitive=false);
    ~H264Decoder();
    H264Decoder(const H264Decoder&)=delete;H264Decoder& operator=(const H264Decoder&)=delete;
    // Called on a COM-initialized worker thread. Returns only genuinely decoded pixels.
    std::optional<CameraFrame> push(const rtp::AccessUnit&);
    std::optional<CameraFrame> drain();
    unsigned decoded()const;
};
}
