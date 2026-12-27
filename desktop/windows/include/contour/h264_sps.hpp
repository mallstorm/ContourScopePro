#pragma once
#include <cstdint>
#include <span>
#include <optional>
namespace contour {
struct H264Size{unsigned coded_width=0,coded_height=0,visible_width=0,visible_height=0;};
std::optional<H264Size> h264_sps_size(std::span<const std::uint8_t> nal);
struct H264AccessCheck{bool valid=true,has_sps=false;};
H264AccessCheck check_h264_annexb(std::span<const std::uint8_t> input);
}
