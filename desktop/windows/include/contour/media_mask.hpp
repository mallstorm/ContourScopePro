#pragma once
#include "contour/domain.hpp"
#include "contour/stream_probe.hpp"
#include <string_view>
namespace contour {
// One explicitly chosen HTTP(S) origin. Never expands host, port or query.
// Max 32 distinct candidates; reject excessive combinations instead of truncating silently.
struct MediaMaskOptions {
    unsigned first=1,last=10;
    std::vector<std::string> wildcards={"","live","stream","hls"};
    std::vector<std::string> channel_names;
};
struct MediaMaskPlan {
    std::string origin;
    std::vector<Url> candidates;
};
MediaMaskPlan parse_media_mask(std::string pattern,const MediaMaskOptions& options={});
bool channel_mask_matches(std::string_view pattern,std::string_view name);
struct MediaMaskHit {Url url;StreamProbe sample;};
struct MediaMaskResult {
    unsigned requested=0,checked=0,unavailable=0,manifest_only=0;
    bool cancelled=false,limited=false;
    std::vector<MediaMaskHit> hits;
};
#ifdef _WIN32
MediaMaskResult scan_media_mask(const MediaMaskPlan&,const std::string& route,std::stop_token stop={});
#endif
}
