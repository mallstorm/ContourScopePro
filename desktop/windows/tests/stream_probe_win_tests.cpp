#include "contour/stream_probe.hpp"
#include "contour/iptv.hpp"
#include "contour/media_mask.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=3&&argc!=4)throw std::runtime_error("URL and expectation required");auto url=Url::parse(argv[1]);const std::string expect=argv[2];
    if(expect=="mask"){
        auto plan=parse_media_mask(url.origin()+"/channels/%02d{1-4}.ts?ticket=owned");std::stop_source already;already.request_stop();auto cancelled=scan_media_mask(plan,"owned fixture",already.get_token());
        if(!cancelled.cancelled||cancelled.checked||!cancelled.hits.empty())throw std::runtime_error("Cancelled mask requested traffic");
        auto result=scan_media_mask(plan,"owned fixture");
        if(result.cancelled||result.limited||result.checked!=4||result.requested!=4||result.hits.size()!=1||result.hits[0].url.path!="/channels/01.ts?ticket=owned"||result.hits[0].sample.bytes!=564||result.unavailable!=3)throw std::runtime_error("Unexpected mask scan result");
        std::cout<<"PASS native owned URL mask: one actual TS hit; HTML, encrypted and 404 not hits; no requests when cancelled\n";return 0;
    }
    if(expect.starts_with("record-")){
        if(argc!=4)throw std::runtime_error("Recording path required");
        auto path=std::filesystem::path(argv[3]);std::stop_source stop;if(expect=="record-cancel")stop.request_stop();
        auto r=record_stream(url,path,20,1024*1024,stop.get_token());
        auto need=[&](bool ok){if(!ok)throw std::runtime_error(r.detail);};
        if(expect=="record-ts")need(r.state==RecordingState::saved&&!r.hls&&r.bytes==564&&r.file==path);
        else if(expect=="record-vod"||expect=="record-live")need(r.state==RecordingState::saved&&r.hls&&r.bytes==1128&&r.segments==2&&r.file==path);
        else if(expect=="record-partial"){auto partial=path;partial.replace_extension(".partial.ts");need(r.state==RecordingState::partial&&r.bytes==564&&r.file==partial&&!std::filesystem::exists(path));}
        else if(expect=="record-existing")need(r.state==RecordingState::failed&&r.bytes==0&&r.file.empty()&&std::filesystem::exists(path));
        else need(r.state==RecordingState::failed&&r.bytes==0&&r.file.empty()&&!std::filesystem::exists(path));
        std::cout<<"PASS native "<<expect<<"\n";return 0;
    }
    if(expect=="archive"){
        TvChannel c{"owned","group","owned",url.string(),"append","?utc={utc}&duration={duration}",7};
        auto ar=archive_url(c,1799996100,1799996400,1800000000);if(!ar)throw std::runtime_error("Archive URL generation failed");
        auto result=probe_stream(Url::parse(*ar),"owned archive fixture");
        if(result.state!=StreamProbeState::sample||result.bytes!=564)throw std::runtime_error(result.detail);
        std::cout<<"PASS native archive template and request\n";return 0;
    }
    auto r=probe_stream(url,"Owned current-route fixture");
    auto need=[&](bool ok){if(!ok)throw std::runtime_error(r.detail+" / "+r.container+" / "+r.video+" / "+r.audio);};
    if(expect=="hls"){need(r.state==StreamProbeState::sample&&r.container=="HLS · MPEG-TS"&&r.video=="H.264"&&r.audio=="AAC"&&r.resolution=="1920x1080"&&r.bitrate_kbps==2000&&r.segments==2&&r.variants==2&&r.live&&r.bytes==564);}
    else if(expect=="ts"){need(r.state==StreamProbeState::sample&&r.container=="MPEG-TS"&&r.video=="H.264"&&r.audio=="AAC"&&r.bytes==564);}
    else if(expect=="encrypted"){need(r.state==StreamProbeState::encrypted&&r.encrypted&&r.bytes==0);}
    else if(expect=="manifest"){need(r.state==StreamProbeState::manifest&&r.bytes==0);}
    else if(expect=="denied"){need(r.state==StreamProbeState::denied&&r.bytes==0);}
    else if(expect=="invalid"){need(r.state==StreamProbeState::invalid);}
    else if(expect=="reject-tls"){need(r.state==StreamProbeState::unavailable&&r.bytes==0);}
    else throw std::runtime_error("Unknown expectation");
    std::stop_source stop;stop.request_stop();need(probe_stream(url,"fixture",stop.get_token()).state==StreamProbeState::cancelled);
    std::cout<<"PASS native stream "<<expect<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
