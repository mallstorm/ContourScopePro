#pragma once
#include "contour/qr_scan_win.hpp"
#include <chrono>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
struct IMFSample;
namespace contour {
// Device identity is session-only and comes from MF video capture enumeration.
// Enumeration does not activate devices. No URL/path input, audio or automatic start.
void wipe_qr_device_text(std::wstring&)noexcept;
struct QrCameraDevice {
    std::wstring id,label;
    QrCameraDevice()=default;
    QrCameraDevice(std::wstring_view id,std::wstring_view label);
    QrCameraDevice(const QrCameraDevice&);
    QrCameraDevice& operator=(const QrCameraDevice&);
    QrCameraDevice(QrCameraDevice&&)noexcept=default;
    QrCameraDevice& operator=(QrCameraDevice&&)noexcept;
    ~QrCameraDevice();
};
struct QrCameraFrame {
    unsigned width=0,height=0;
    std::vector<std::uint8_t> luminance;
    QrCameraFrame()=default;
    QrCameraFrame(QrCameraFrame&&)noexcept=default;
    QrCameraFrame& operator=(QrCameraFrame&&)noexcept;
    QrCameraFrame(const QrCameraFrame&)=delete;
    QrCameraFrame& operator=(const QrCameraFrame&)=delete;
    ~QrCameraFrame();
};
// Callback is a borrowed memory-only frame on the capture worker, never a saved image.
// No callback once the exact capture has observed cancellation; caller must also gate
// any queued UI copy by its own session generation.
using QrCameraPreview=std::function<void(const QrCameraFrame&)>;
std::vector<QrCameraDevice> list_qr_cameras(std::stop_token={});
QrScanResult scan_qr_camera(const std::wstring& selected_id,std::stop_token,const QrCameraPreview& = {});
namespace qr_camera_detail {
// Shared capture frame conversion and one-result loop, exercised by owned MF samples.
// No file/device/network access in these helpers.
QrCameraFrame rgb32_frame(IMFSample*,unsigned width,unsigned height,long stride,std::stop_token);
using NextFrame=std::function<std::optional<QrCameraFrame>(std::stop_token)>;
QrScanResult scan_frames(const NextFrame&,std::stop_token,const QrCameraPreview& = {},std::chrono::milliseconds duration=std::chrono::seconds(60));
}
}
