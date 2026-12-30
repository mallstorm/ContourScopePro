#pragma once
#include <filesystem>
#include <span>
#include <cstdint>
#include <stop_token>
#include <string>
#include <vector>
namespace contour {
struct QrHit {
    std::string format;
    std::string text;
};
struct QrScanResult {
    std::vector<QrHit> hits;
    unsigned skipped=0; // binary, partial structured append or unsafe/non-text values
};
void clear_qr_result(QrScanResult&)noexcept;
// Bounded packed luminance, shared by WIC and local capture. Caller owns/wipes pixels.
QrScanResult decode_qr_luminance(std::span<const std::uint8_t>,unsigned width,unsigned height,std::stop_token={});
// Offline image only. No automatic navigation, proxy import, clipboard or history.
QrScanResult scan_qr_image(const std::filesystem::path&,std::stop_token={});
}
