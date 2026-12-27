#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace contour {
struct RfbRect {unsigned x=0,y=0,width=0,height=0;std::int32_t encoding=0;};
struct RfbFrame {
    unsigned width=0,height=0;
    std::vector<std::uint8_t> bgra;
    bool has_pixels=false;
    void resize(unsigned width,unsigned height);
    void raw(const RfbRect& rect,std::span<const std::uint8_t> source);
    void copy(const RfbRect& rect,unsigned source_x,unsigned source_y);
};
std::string rfb_version(std::string_view offer);
unsigned rfb_minor(std::string_view version);
std::vector<std::uint8_t> rfb_pixel_format();
std::vector<std::uint8_t> rfb_encodings();
std::vector<std::uint8_t> rfb_update_request(unsigned width,unsigned height,bool incremental);
std::vector<std::uint8_t> rfb_pointer(unsigned x,unsigned y,unsigned mask);
std::vector<std::uint8_t> rfb_key(std::uint32_t keysym,bool down);
std::uint8_t rfb_reverse_bits(std::uint8_t b);
RfbRect rfb_rect(std::span<const std::uint8_t> data);
constexpr std::uint64_t rfb_frame_limit=4096ull*2160;
}
