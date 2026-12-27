#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>
namespace contour {
struct MobileRadioProfile{
    std::optional<std::array<std::uint8_t,16>> adapter_key; // RAM only, never shown/exported
    std::optional<unsigned> bars;
    std::optional<int> connectivity,registration;
    std::optional<std::uint32_t> data_class;
};
struct MobileRadioSnapshot{unsigned profiles_examined=0,unclassified=0;std::vector<MobileRadioProfile> mobile;};
class RadioUnavailable:public std::runtime_error{public:using std::runtime_error::runtime_error;};
MobileRadioSnapshot read_mobile_radio();
}
