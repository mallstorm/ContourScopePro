#pragma once
#include "contour/rtp_h264.hpp"
namespace contour::rtp {
enum class G711Law{pcmu,pcma};
inline constexpr unsigned g711_sample_rate=8000,g711_channels=1;
inline constexpr std::size_t g711_max_samples=1600; // 200ms bounded packet
bool g711_payload_type(G711Law,unsigned payload_type);
// Signed native int16 PCM at 8000 Hz mono. No resampling, device, padding, concealment.
std::vector<std::int16_t> decode_g711(G711Law,std::span<const std::uint8_t> octets);
struct G711Block {
    std::vector<std::int16_t> pcm;
    std::uint32_t timestamp=0,ssrc=0;
    std::uint16_t sequence=0;
    bool marker=false,first=false;
    unsigned missing_packets=0; // forward sequence gap, not a total session metric
    std::uint32_t unobserved_samples=0; // forward timestamp gap; can include sender silence
    bool discontinuous()const{return missing_packets||unobserved_samples;}
};
class G711 {
    const G711Law law_;
    const std::uint8_t pt_;
    std::optional<std::uint32_t> ssrc_,next_stamp_;
    std::optional<std::uint16_t> next_seq_;
    bool needs_reset_=false;
public:
    G711(G711Law,unsigned payload_type);
    std::optional<G711Block> feed(std::span<const std::uint8_t> packet);
    // Sticky uncertain timeline/large restart requires explicit owner reset (new session).
    bool needs_reset()const{return needs_reset_;}
    void reset(){ssrc_.reset();next_stamp_.reset();next_seq_.reset();needs_reset_=false;}
};
}
