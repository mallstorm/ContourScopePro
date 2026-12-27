#pragma once
#include <cstdint>
#include <span>
#include <vector>
namespace contour {
enum class YuvMatrix{bt601,bt709};
struct VideoCrop{unsigned x=0,y=0,width=0,height=0;};
struct CameraFrame{unsigned width=0,height=0;std::vector<std::uint8_t> bgra;};
CameraFrame nv12_bgra(std::span<const std::uint8_t>,unsigned width,unsigned height,unsigned stride,VideoCrop crop,YuvMatrix matrix,bool full_range);
}
