#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
namespace contour {
enum class MediaPhase { empty, opening, ready, starting, playing, paused, seeking, ended, failed, unavailable, closed };
enum class MediaEvent { ready, playing, paused, seeking, seeked, ended, first_frame, failed };
struct MediaState {
    std::uint64_t generation=0;
    MediaPhase phase=MediaPhase::empty;
    double position=0,duration=0,volume=0.5;
    bool first_frame=false,has_audio=false,has_video=false,remote=false;
    std::string error;
    void begin();
    bool event(std::uint64_t source,MediaEvent event);
    void clock(double time,double length);
    bool playable() const;
    bool ticking() const;
    void close();
};
std::string media_phase_name(MediaPhase phase);
// Container identification only: decoding and codec availability belong to Media Foundation.
// Prefix is bounded to 64 KiB by the native file opener. No playlists or URL input.
std::string media_container(std::string_view extension,std::span<const unsigned char> prefix,std::uint64_t size);
}
