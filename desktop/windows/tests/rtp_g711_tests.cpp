#include "contour/rtp_g711.hpp"
#include "contour/rtsp_wire.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
using namespace contour;
using namespace contour::rtp;
namespace {
void require(bool ok,const char* name){if(!ok){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}}
template<class F>void reject(F f,const char* name){try{f();}catch(const std::exception&){return;}require(false,name);}
Bytes hex(std::string_view s){Bytes b;for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s.substr(i,2)),nullptr,16)));return b;}
Bytes packet(unsigned pt,std::uint16_t seq,std::uint32_t ts,const Bytes& b,unsigned ssrc=0x12345678,bool marker=false){
    Bytes out{0x80,static_cast<std::uint8_t>(pt|(marker?128:0)),static_cast<std::uint8_t>(seq>>8),static_cast<std::uint8_t>(seq)};
    for(auto v:{ts,static_cast<std::uint32_t>(ssrc)})for(int i=24;i>=0;i-=8)out.push_back(static_cast<std::uint8_t>(v>>i));
    out.insert(out.end(),b.begin(),b.end());return out;
}
Bytes frame(unsigned channel,const Bytes& bytes){
    Bytes out{0x24,static_cast<std::uint8_t>(channel),static_cast<std::uint8_t>(bytes.size()>>8),static_cast<std::uint8_t>(bytes.size())};out.insert(out.end(),bytes.begin(),bytes.end());return out;
}
// Independently decoded reference for every possible byte by FFmpeg 7.1.6 pcm_alaw/pcm_mulaw.
const std::vector<std::int16_t> alaw_all={-5504,-5248,-6016,-5760,-4480,-4224,-4992,-4736,-7552,-7296,-8064,-7808,-6528,-6272,-7040,-6784,-2752,-2624,-3008,-2880,-2240,-2112,-2496,-2368,-3776,-3648,-4032,-3904,-3264,-3136,-3520,-3392,-22016,-20992,-24064,-23040,-17920,-16896,-19968,-18944,-30208,-29184,-32256,-31232,-26112,-25088,-28160,-27136,-11008,-10496,-12032,-11520,-8960,-8448,-9984,-9472,-15104,-14592,-16128,-15616,-13056,-12544,-14080,-13568,-344,-328,-376,-360,-280,-264,-312,-296,-472,-456,-504,-488,-408,-392,-440,-424,-88,-72,-120,-104,-24,-8,-56,-40,-216,-200,-248,-232,-152,-136,-184,-168,-1376,-1312,-1504,-1440,-1120,-1056,-1248,-1184,-1888,-1824,-2016,-1952,-1632,-1568,-1760,-1696,-688,-656,-752,-720,-560,-528,-624,-592,-944,-912,-1008,-976,-816,-784,-880,-848,5504,5248,6016,5760,4480,4224,4992,4736,7552,7296,8064,7808,6528,6272,7040,6784,2752,2624,3008,2880,2240,2112,2496,2368,3776,3648,4032,3904,3264,3136,3520,3392,22016,20992,24064,23040,17920,16896,19968,18944,30208,29184,32256,31232,26112,25088,28160,27136,11008,10496,12032,11520,8960,8448,9984,9472,15104,14592,16128,15616,13056,12544,14080,13568,344,328,376,360,280,264,312,296,472,456,504,488,408,392,440,424,88,72,120,104,24,8,56,40,216,200,248,232,152,136,184,168,1376,1312,1504,1440,1120,1056,1248,1184,1888,1824,2016,1952,1632,1568,1760,1696,688,656,752,720,560,528,624,592,944,912,1008,976,816,784,880,848};
const std::vector<std::int16_t> mulaw_all={-32124,-31100,-30076,-29052,-28028,-27004,-25980,-24956,-23932,-22908,-21884,-20860,-19836,-18812,-17788,-16764,-15996,-15484,-14972,-14460,-13948,-13436,-12924,-12412,-11900,-11388,-10876,-10364,-9852,-9340,-8828,-8316,-7932,-7676,-7420,-7164,-6908,-6652,-6396,-6140,-5884,-5628,-5372,-5116,-4860,-4604,-4348,-4092,-3900,-3772,-3644,-3516,-3388,-3260,-3132,-3004,-2876,-2748,-2620,-2492,-2364,-2236,-2108,-1980,-1884,-1820,-1756,-1692,-1628,-1564,-1500,-1436,-1372,-1308,-1244,-1180,-1116,-1052,-988,-924,-876,-844,-812,-780,-748,-716,-684,-652,-620,-588,-556,-524,-492,-460,-428,-396,-372,-356,-340,-324,-308,-292,-276,-260,-244,-228,-212,-196,-180,-164,-148,-132,-120,-112,-104,-96,-88,-80,-72,-64,-56,-48,-40,-32,-24,-16,-8,0,32124,31100,30076,29052,28028,27004,25980,24956,23932,22908,21884,20860,19836,18812,17788,16764,15996,15484,14972,14460,13948,13436,12924,12412,11900,11388,10876,10364,9852,9340,8828,8316,7932,7676,7420,7164,6908,6652,6396,6140,5884,5628,5372,5116,4860,4604,4348,4092,3900,3772,3644,3516,3388,3260,3132,3004,2876,2748,2620,2492,2364,2236,2108,1980,1884,1820,1756,1692,1628,1564,1500,1436,1372,1308,1244,1180,1116,1052,988,924,876,844,812,780,748,716,684,652,620,588,556,524,492,460,428,396,372,356,340,324,308,292,276,260,244,228,212,196,180,164,148,132,120,112,104,96,88,80,72,64,56,48,40,32,24,16,8,0};
const Bytes alaw_wave=hex("2a2826320a1a6a7a455d575555d5d5d5d7ddc5faea9a8ab2a6a8aab2d532d5c7"),mulaw_wave=hex("00020c18202f3f4e676f7b7e7efffffefbefe7cebfafa0988c828098ff18ffe4");
const std::vector<std::int16_t> alaw_pcm={-32256,-30208,-19968,-12032,-8064,-4032,-2016,-1008,-264,-136,-40,-8,-8,8,8,8,40,136,264,1008,2016,4032,8064,12032,19968,30208,32256,12032,8,-12032,8,296};
const std::vector<std::int16_t> mulaw_pcm={-32124,-30076,-19836,-11900,-7932,-4092,-1980,-988,-260,-132,-32,-8,-8,0,0,8,32,132,260,988,1980,4092,7932,11900,19836,30076,32124,11900,0,-11900,0,308};
const std::string video="v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=control:trackID=1\r\n";
const std::string static_audio="m=audio 0 RTP/AVP 0 8\r\na=control:trackID=2\r\n";
void law_test(G711Law law,unsigned pt,const Bytes& wave,const std::vector<std::int16_t>& pcm){
    G711 d(law,pt);auto first=d.feed(packet(pt,65535,0xfffffff0,wave,42,true));
    require(first&&first->pcm==pcm&&first->timestamp==0xfffffff0&&first->sequence==65535&&first->ssrc==42&&first->marker&&first->first&&!first->discontinuous(),"owned exact first waveform");
    std::uint32_t next=0xfffffff0u+static_cast<std::uint32_t>(wave.size());
    require(!d.feed(packet(pt,0,next,wave,43))&&!d.feed(packet(pt==96?97:96,0,next,wave,42)),"foreign SSRC and PT ignored");
    require(!d.feed(Bytes{0x80,static_cast<std::uint8_t>(pt),0,1}),"truncated RTP base header");
    auto malformed=packet(pt,0,next,wave,42);malformed[0]=0x40;require(!d.feed(malformed),"bad RTP version");
    malformed=packet(pt,0,next,Bytes{},42);require(!d.feed(malformed),"empty G.711");
    malformed=packet(pt,0,next,Bytes(g711_max_samples+1,255),42);require(!d.feed(malformed),"oversize packet");
    malformed=packet(pt,0,next,wave,42);malformed[0]|=0x10;malformed.resize(13);require(!d.feed(malformed),"truncated extension");
    malformed=packet(pt,0,next,wave,42);malformed[0]|=0x20;malformed.back()=255;require(!d.feed(malformed),"invalid padding");
    malformed=packet(pt,0,next,wave,42);malformed[0]|=1;require(!d.feed(malformed),"CSRC mixer refused");
    auto good=packet(pt,0,next,wave,42);good[0]|=0x20;good.insert(good.end(),{0,0,3});
    auto second=d.feed(good);require(second&&second->pcm==pcm&&second->sequence==0&&second->timestamp==next&&!second->first&&!second->discontinuous(),"sequence and timestamp wrap exact, padding excluded");
    next+=static_cast<std::uint32_t>(wave.size());
    require(!d.feed(packet(pt,0,next-wave.size(),wave,42)),"duplicate rejected");
    auto gap=d.feed(packet(pt,3,next+64,wave,42));require(gap&&gap->pcm==pcm&&gap->missing_packets==2&&gap->unobserved_samples==64&&gap->discontinuous(),"two missing packets, real samples only");
    next+=64+static_cast<std::uint32_t>(wave.size());
    require(!d.feed(packet(pt,2,next-64,wave,42)),"late packet cannot duplicate PCM");
    auto silence=d.feed(packet(pt,4,next+80,wave,42,true));
    require(silence&&silence->pcm==pcm&&!silence->missing_packets&&silence->unobserved_samples==80&&silence->marker,"timestamp-only gap not counted as packet loss or synthesized PCM");
    next+=80+static_cast<std::uint32_t>(wave.size());
    require(!d.feed(packet(pt,5,next-1,wave,42))&&d.needs_reset(),"overlap/backward timestamp fail closed");
    require(!d.feed(packet(pt,5,next,wave,42)),"sticky reset blocks later old timeline");
    d.reset();auto fresh=d.feed(packet(pt,11,77,wave,99));
    require(fresh&&fresh->first&&fresh->ssrc==99&&!fresh->discontinuous()&&!d.needs_reset(),"owner new-session reset");
    require(!d.feed(packet(pt,3013,9999,wave,99))&&d.needs_reset(),"large sequence jump bounded");
    d.reset();require(d.feed(packet(pt,0,0,wave,42)).has_value(),"restart");
    require(!d.feed(packet(pt,1,480001+static_cast<unsigned>(wave.size()),wave,42))&&d.needs_reset(),"large timestamp jump bounded");
    d.reset();require(d.feed(packet(pt,0,0,wave,42)).has_value(),"restart again");
    require(!d.feed(packet(pt,2,static_cast<unsigned>(wave.size()),wave,42))&&d.needs_reset(),"missing packet cannot have zero elapsed samples");
}
}
int main(){
    Bytes all(256);for(unsigned i=0;i<256;++i)all[i]=static_cast<std::uint8_t>(i);
    require(g711_sample_rate==8000&&g711_channels==1,"fixed signed PCM mono 8k");
    require(decode_g711(G711Law::pcma,all)==alaw_all&&decode_g711(G711Law::pcmu,all)==mulaw_all,"all 512 code points independent FFmpeg reference");
    require(decode_g711(G711Law::pcma,alaw_wave)==alaw_pcm&&decode_g711(G711Law::pcmu,mulaw_wave)==mulaw_pcm,"independently encoded signed input ramp");
    require(decode_g711(G711Law::pcma,Bytes(g711_max_samples,0xd5)).size()==g711_max_samples,"bounded 200 ms accepted");
    reject([]{decode_g711(G711Law::pcmu,Bytes{});},"empty decode");
    reject([]{decode_g711(G711Law::pcma,Bytes(g711_max_samples+1,0));},"decode cap");
    reject([]{G711 d(G711Law::pcma,0);},"wrong static pt");reject([]{G711 d(G711Law::pcmu,8);},"wrong static pt 2");
    reject([]{G711 d(G711Law::pcma,256);},"PT integer no truncation");
    law_test(G711Law::pcma,8,alaw_wave,alaw_pcm);law_test(G711Law::pcmu,0,mulaw_wave,mulaw_pcm);
    law_test(G711Law::pcma,97,alaw_wave,alaw_pcm);law_test(G711Law::pcmu,127,mulaw_wave,mulaw_pcm);
    auto uri=rtsp::parse_uri("rtsp://127.0.0.1:8554/live/");
    auto select=[&](const std::string& s,G711Law law){return rtsp::parse_g711_sdp(uri,s,law,rtsp::VideoCodec::h264);};
    auto a=select(video+static_audio,G711Law::pcma),u=select(video+static_audio,G711Law::pcmu);
    require(a.payload_type==8&&a.law==G711Law::pcma&&u.payload_type==0&&u.law==G711Law::pcmu&&a.control.string()=="rtsp://127.0.0.1:8554/live/trackID=2"&&a.aggregate.string()==uri.string(),"exact static mappings and endpoint");
    const std::string dyn="m=audio 0 RTP/AVP/TCP 97\r\na=rtpmap:97 PCMa/8000/1\r\na=control:trackID=2\r\n";
    auto dynamic=select(video+dyn,G711Law::pcma);require(dynamic.payload_type==97&&dynamic.law==G711Law::pcma,"dynamic exact mono 8000");
    require(select(video+"m=audio 0 RTP/AVP 98\na=rtpmap:98 PCMU/8000\na=control:trackID=2\n",G711Law::pcmu).payload_type==98,"omitted channel count defaults mono");
    require(rtsp::parse_sdp(uri,video+dyn).payload_type==96,"legacy H264 does not select/audio negotiate");
    for(auto bad:{"m=audio 0 RTP/AVP 8\na=rtpmap:8 PCMU/8000\na=control:trackID=2\n",
        "m=audio 0 RTP/AVP 97\na=rtpmap:97 PCMA/16000\na=control:trackID=2\n","m=audio 0 RTP/AVP 97\na=rtpmap:97 PCMA/8000/2\na=control:trackID=2\n",
        "m=audio 0 RTP/AVP 20\na=rtpmap:20 PCMA/8000\na=control:trackID=2\n","m=audio 0 RTP/AVP 97\na=control:trackID=2\n",
        "m=audio 0 UDP 8\na=control:trackID=2\n","m=audio 0 RTP/AVP 8\na=control:*\n",
        "m=audio 0 RTP/AVP 8\na=control:trackID=1\n","m=audio 0 RTP/AVP 8\na=control:rtsp://127.0.0.1:8554/live/\n",
        "m=audio 0 RTP/AVP 8\na=control:rtsp://127.0.0.2:8554/live\n","m=audio 0 RTP/AVP 8\na=control:rtsp://127.0.0.1:8555/live\n",
        "m=audio 0 RTP/AVP 8\na=control:http://127.0.0.1:8554/live\n","m=audio 0 RTP/AVP 8\na=control:trackID=2\na=control:trackID=3\n",
        "m=audio 0 RTP/AVP 8 8\na=control:trackID=2\n","m=audio 0 RTP/AVP 8\na=fmtp:8 mode=other\na=control:trackID=2\n",
        "m=audio 0 RTP/AVP 8\na=rtpmap:8 PCMA/8000\na=rtpmap:8 PCMA/8000\na=control:trackID=2\n",
        "m=audio 0 RTP/AVP 8\na=rtpmap:99 PCMA/8000\na=control:trackID=2\n"})
        reject([&]{select(video+bad,G711Law::pcma);},"invalid or foreign audio SDP");
    reject([&]{select(video+static_audio+dyn,G711Law::pcma);},"ambiguous explicitly requested law");
    reject([&]{select(video+dyn,G711Law::pcmu);},"requested law absent: no substitution");
    reject([&]{select("v=0\na=control:*\na=control:*\nm=video 0 RTP/AVP 96\na=rtpmap:96 H264/90000\na=control:trackID=1\n"+static_audio,G711Law::pcma);},"duplicate aggregate");
    auto nonstar=video;nonstar.replace(nonstar.find("a=control:*"),11,"a=control:aggregate");auto selected=select(nonstar+dyn,G711Law::pcma);
    require(selected.aggregate.string()=="rtsp://127.0.0.1:8554/live/aggregate","exact same non-star aggregate");
    require(rtsp::transport_tcp("RTP/AVP/TCP;unicast;interleaved=0-1")&&rtsp::transport_tcp("RTP/AVP/TCP;unicast;interleaved=2-3;mode=play",rtsp::TrackChannels::audio),"exact independent TCP pairs");
    require(!rtsp::transport_tcp("RTP/AVP/TCP;unicast;interleaved=2-3")&&!rtsp::transport_tcp("RTP/AVP/TCP;unicast;interleaved=0-1",rtsp::TrackChannels::audio),"default video cannot accept audio pair");
    for(auto bad:{"RTP/AVP/TCP;unicast;interleaved=2-3;interleaved=2-3","RTP/AVP/TCP;unicast;interleaved=2-3;destination=127.0.0.1","RTP/AVP/TCP;unicast;interleaved=2-4","RTP/AVP/TCP;multicast;interleaved=2-3","RTP/AVP;unicast;client_port=2-3"})
        require(!rtsp::transport_tcp(bad,rtsp::TrackChannels::audio),"invalid audio TCP transport");
    // Real encoded owned H264 bytes, independent G.711 waveform; same pure RTSP reader,
    // separate channels and depacketizers. No network/device or fake output.
    auto sps=hex("6764100aacb88f60220000030002000003000408"),pps=hex("68ee0f2c8b"),idr=hex("65888404bffee8c9fccb2b2fe3d437b34629b349a71cc23d1d23feb907664bc821c162c1");
    H264 vd(96);vd.parameter_sets(sps,pps);G711 ad(G711Law::pcma,97);
    auto v=frame(0,packet(96,1,90000,idr,11,true)),aud=frame(2,packet(97,500,8000,alaw_wave,22,true));
    auto rtcp_video=frame(1,Bytes{0x80,200,0,1,0,0,0,11}),rtcp_audio=frame(3,Bytes{0x80,200,0,1,0,0,0,22});
    Bytes expected_video;for(const auto& n:{sps,pps,idr}){expected_video.insert(expected_video.end(),{0,0,0,1});expected_video.insert(expected_video.end(),n.begin(),n.end());}
    require(!vd.feed(packet(97,500,8000,alaw_wave,22,true))&&!ad.feed(packet(96,1,90000,idr,11,true)),"foreign media PT cannot bind other decoder");
    Bytes stream;for(auto& f:{v,rtcp_video,aud,rtcp_audio})stream.insert(stream.end(),f.begin(),f.end());
    rtsp::Reader reader;unsigned video_count=0,audio_count=0,ignored_rtcp=0;
    for(auto x:stream){reader.feed(std::span<const std::uint8_t>(&x,1));auto f=reader.next();if(!f)continue;
        auto p=std::get<rtsp::Interleaved>(*f);
        if(p.channel==0){auto r=vd.feed(p.payload);require(r&&r->idr&&r->timestamp==90000&&r->annexb==expected_video,"actual video independent exact Annex B");++video_count;}
        else if(p.channel==2){auto r=ad.feed(p.payload);require(r&&r->pcm==alaw_pcm&&r->timestamp==8000&&r->ssrc==22,"actual audio independent stream");++audio_count;}
        else {require(p.channel==1||p.channel==3,"only negotiated channel pair");++ignored_rtcp;}
    }
    require(video_count==1&&audio_count==1&&ignored_rtcp==2&&!reader.next(),"exact fragmented channels 0/1 and 2/3");
    std::cout<<"PASS G.711 PCMA/PCMU signed PCM16 mono 8000: all512 independent FFmpeg vectors + encoded waveform, static/dynamic explicit SDP, exact RTP/timestamp wrap/gaps/reset, interleaved video/audio/ignored RTCP\n";
}
