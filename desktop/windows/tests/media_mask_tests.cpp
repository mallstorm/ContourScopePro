#include "contour/media_mask.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){try{
    unsigned checks=0;auto need=[&](bool ok){if(!ok)throw std::runtime_error("mask check "+std::to_string(checks+1));++checks;};
    auto plan=parse_media_mask("https://Example.com:443/channel/%02d{8-11}.ts?signature=unchanged");
    need(plan.origin=="https://example.com"&&plan.candidates.size()==4);
    need(plan.candidates[0].path=="/channel/08.ts?signature=unchanged"&&plan.candidates[3].path=="/channel/11.ts?signature=unchanged");
    auto multi=parse_media_mask("http://127.0.0.1:8080/(live|vod)/%d{1-2}.(ts|m3u8)");
    need(multi.candidates.size()==8&&multi.candidates[0].path=="/live/1.ts"&&multi.candidates[1].path=="/live/1.m3u8"&&multi.candidates.back().path=="/vod/2.m3u8");
    MediaMaskOptions options;options.first=3;options.last=4;options.channel_names={"Матч ТВ","News HD"};options.wildcards={"", "hls"};
    auto names=parse_media_mask("https://example.com/(.*)channel_name/%d.ts",options);
    need(names.candidates.size()==8&&names.candidates[0].path.find("%D0%9C")!=std::string::npos&&names.candidates.back().path=="/hlsNews%20HD/4.ts");
    auto percent=parse_media_mask("https://example.com/live/%D1%82-%d{0-1}.ts");
    need(percent.candidates.size()==2&&percent.candidates[0].path=="/live/%D1%82-0.ts");
    auto duplicates=parse_media_mask("https://example.com/(live|live)/%d{1-2}.ts");need(duplicates.candidates.size()==2);
    for(auto bad:{"https://%d{1-2}.example.com/a.ts","https://example.com:%d{90-91}/a.ts","https://example.com/a/%d{1-33}.ts","https://example.com/%d{1-6}/%d{1-6}.ts","https://example.com/a/%d{3-1}.ts","https://example.com/a/%d.ts?token=%d","https://example.com/../%d.ts","https://example.com/%2e%2e/%d.ts","https://example.com/%2f/%d.ts","https://example.com/%d{1-2}.ts#secret","https://example.com/(http://other|ok)/%d.ts","https://example.com/xx/abc.ts","https://example.com/(live|vod","https://example.com/channel_name.ts","https://example.com/%q.ts","rtsp://example.com/%d.ts"}){
        bool rejected=false;try{(void)parse_media_mask(bad);}catch(...){rejected=true;}need(rejected);
    }
    need(channel_mask_matches("матч*","МАТЧ HD"));
    need(channel_mask_matches("?HD","ТHD"));
    need(channel_mask_matches("News ?D","news HD"));
    need(!channel_mask_matches("?HD","XXHD"));
    need(channel_mask_matches("е*","Ёлка"));
    need(!channel_mask_matches("*",std::string("\xc0\x80",2)));
    std::cout<<"PASS "<<checks<<" media mask tests\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
