#include "contour/stream_probe.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("URL and expectation required");auto url=Url::parse(argv[1]);const std::string expect=argv[2];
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
