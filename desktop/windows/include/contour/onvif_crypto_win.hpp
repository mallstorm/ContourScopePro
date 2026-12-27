#pragma once
#include "contour/onvif_auth.hpp"
namespace contour {
CameraBytes camera_cng_hash(CameraHash,std::span<const std::uint8_t>);
CameraBytes camera_nonce();
std::string camera_utc();
}
