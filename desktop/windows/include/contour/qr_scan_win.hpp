#pragma once
#include <filesystem>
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
// Offline image only. No automatic navigation, proxy import, clipboard or history.
QrScanResult scan_qr_image(const std::filesystem::path&,std::stop_token={});
}
