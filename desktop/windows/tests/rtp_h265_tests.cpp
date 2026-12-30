#include "contour/rtsp_wire.hpp"
#include "contour/rtp_h265.hpp"
#include <algorithm>
#include <iostream>
#include <cstdlib>
#include <stdexcept>
using namespace contour;
using namespace contour::rtp;
namespace {
void require(bool ok,const char* msg){if(!ok){std::cerr<<"FAIL "<<msg<<"\n";std::exit(1);}}
template<class F>void reject(F f,const char* msg){try{f();}catch(const std::exception&){return;}require(false,msg);}
Bytes hex(std::string_view s){Bytes b;for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s.substr(i,2)),nullptr,16)));return b;}
// Independently encoder-generated, not made-up slice headers. FFmpeg libx265 Main,
// 64x48 red, 1fps, 2 frames; first IDR then trail P. Reproduction in STATUS.
const Bytes vps=hex("40010c01ffff01600000030090000003000003001e959809");
const Bytes sps=hex("42010101600000030090000003000003001ea02083165959ae4caf0168080000030008000003000840");
const Bytes pps=hex("4401c173d089");
const Bytes idr=hex("2801af1380f525ccfff9cd47ff6c19e1ee6faf683772bc1c");
const Bytes trail=hex("0201d0097e10c627f336d080");
Bytes pkt(unsigned seq,std::uint32_t time,bool marker,const Bytes& b,unsigned ssrc=0x01020304,unsigned pt=96){
    Bytes r{0x80,static_cast<std::uint8_t>(pt|(marker?128:0)),
        static_cast<std::uint8_t>(seq>>8),static_cast<std::uint8_t>(seq)};
    for(auto v:{time,static_cast<std::uint32_t>(ssrc)})for(int i=24;i>=0;i-=8)r.push_back(static_cast<std::uint8_t>(v>>i));
    r.insert(r.end(),b.begin(),b.end());return r;
}
Bytes ap(std::initializer_list<Bytes> ns){Bytes b{96,1};for(auto& n:ns){b.push_back(static_cast<std::uint8_t>(n.size()>>8));b.push_back(static_cast<std::uint8_t>(n.size()));b.insert(b.end(),n.begin(),n.end());}return b;}
Bytes fu(const Bytes& n,std::size_t from,std::size_t to,unsigned flags){
    Bytes b{98,n[1],static_cast<std::uint8_t>((n[0]>>1)|flags)};b.insert(b.end(),n.begin()+from,n.begin()+to);return b;
}
Bytes annex(std::initializer_list<Bytes> ns){Bytes b;for(auto& n:ns){b.insert(b.end(),{0,0,0,1});b.insert(b.end(),n.begin(),n.end());}return b;}
void exact(const std::optional<AccessUnit>& au,std::uint32_t time,bool key,const Bytes& bytes){require(au&&au->timestamp==time&&au->idr==key&&au->annexb==bytes,"exact independently encoded access unit");}
H265 dec(){return H265(96,vps,sps,pps);}
void bad_payload(const Bytes& b,const char* why){
    auto d=dec();require(!d.feed(pkt(1,1,true,b))&&d.lost()>0,why);
    require(!d.feed(pkt(2,2,true,trail)),"failure requires IDR recovery");
    exact(d.feed(pkt(3,3,true,idr)),3,true,annex({vps,sps,pps,idr}));
}
std::string sdp(std::string_view extra="",std::string_view control="trackID=1",std::string_view sets=""){
    std::string f=sets.empty()?"sprop-vps=QAEMAf//AWAAAAMAkAAAAwAAAwAelZgJ;sprop-sps=QgEBAWAAAAMAkAAAAwAAAwAeoCCDFllZrkyvAWgIAAADAAgAAAMACEA=;sprop-pps=RAHBc9CJ":std::string(sets);
    return "v=0\r\na=control:*\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H265/90000\r\na=fmtp:96 "+f+std::string(extra)+"\r\na=control:"+std::string(control)+"\r\n";
}
}
int main(){
    auto info=hevc_parameters(vps,sps,pps);
    require(info&&info->width==64&&info->height==48&&info->display_width==64&&info->display_height==48&&info->vps_id==0&&info->sps_id==0&&info->pps_id==0,"actual Main8 parameter chain");
    auto uri=rtsp::parse_uri("rtsp://127.0.0.1:8554/live/");
    auto track=rtsp::parse_sdp(uri,sdp(";profile-id=1;tx-mode=SRST;sprop-max-don-diff=0"),rtsp::VideoCodec::h265);
    require(track.codec==rtsp::VideoCodec::h265&&track.vps==vps&&track.sps==sps&&track.pps==pps&&track.control.string()=="rtsp://127.0.0.1:8554/live/trackID=1","explicit H265 only");
    reject([&]{rtsp::parse_sdp(uri,sdp());},"production legacy H264 selection unchanged");
    for(auto extra:{";sprop-max-don-diff=1",";tx-mode=MRST",";profile-id=2",";sprop-depack-buf-nalus=1",";sprop-max-don-diff=0;sprop-max-don-diff=0",";sprop-pps=RAHBc9CJ",";unsupported=1"})
        reject([&]{rtsp::parse_sdp(uri,sdp(extra),rtsp::VideoCodec::h265);},"unsupported HEVC fmtp");
    for(auto target:{"rtsp://127.0.0.2:8554/live","rtsp://127.0.0.1:8555/live","http://127.0.0.1:8554/live"})
        reject([&]{rtsp::parse_sdp(uri,sdp("",target),rtsp::VideoCodec::h265);},"foreign HEVC control");
    reject([&]{rtsp::parse_sdp(uri,sdp("","track","sprop-vps=QAEMAf//AWAAAAMAkAAAAwAAAwAelZgJ"),rtsp::VideoCodec::h265);},"missing sets");
    reject([&]{rtsp::parse_sdp(uri,sdp("","track","sprop-vps=QAEMAf//AWAAAAMAkAAAAwAAAwAelZgJ,QAEMAf//AWAAAAMAkAAAAwAAAwAelZgJ;sprop-sps=QgEBAWAAAAMAkAAAAwAAAwAeoCCDFllZrkyvAWgIAAADAAgAAAMACEA=;sprop-pps=RAHBc9CJ"),rtsp::VideoCodec::h265);},"multiple set list");
    for(std::size_t n=0;n<vps.size();++n)require(!hevc_parameters(std::span(vps).first(n),sps,pps),"truncated VPS");
    for(std::size_t n=0;n<sps.size();++n)require(!hevc_parameters(vps,std::span(sps).first(n),pps),"truncated SPS");
    for(std::size_t n=0;n<pps.size();++n)require(!hevc_parameters(vps,sps,std::span(pps).first(n)),"truncated PPS");
    require(!hevc_parameters(hex("40010c01ffff016000000300900000030000030078959809"),hex("420101016000000300900000030000030078a003c48011072796566924caf016808000000300800000030084"),hex("4401c172b42240")),"independently encoded oversize rejected");
    require(!hevc_parameters(hex("40010c01ffff02200000030090000003000003001e959809"),hex("42010102200000030090000003000003001ea020831365959ae4caf016808000000300800000030084"),hex("4401c173d089")),"independently encoded main10 rejected");
    require(!hevc_parameters(hex("40010c01ffff0408000003009e0800000300001e959809"),hex("4201010408000003009e0800000300001e90041062cb2b35c995e02d010000030001000003000108"),hex("4401c17318310890")),"independently encoded 444 rejected");
    auto wrong=sps;wrong[3]=2;require(!hevc_parameters(vps,wrong,pps),"unsupported profile");
    wrong=sps;wrong[2]|=0x10;require(!hevc_parameters(vps,wrong,pps),"SPS references absent VPS");
    wrong=pps;wrong[2]=0xa0;require(!hevc_parameters(vps,sps,wrong),"PPS references absent SPS");
    wrong=sps;wrong.resize(65537,0xff);require(!hevc_parameters(vps,wrong,pps),"parameter size cap");
    auto d=dec();
    require(!d.feed(pkt(1,100,true,trail)),"P before IDR suppressed");
    exact(d.feed(pkt(2,200,true,idr)),200,true,annex({vps,sps,pps,idr}));
    exact(d.feed(pkt(3,300,true,trail)),300,false,annex({trail}));
    require(d.lost()==0,"normal sequence");
    auto aggregate=dec();auto packet=pkt(1,7,true,ap({vps,sps,pps,idr}));
    Bytes frame{0x24,0,static_cast<std::uint8_t>(packet.size()>>8),static_cast<std::uint8_t>(packet.size())};frame.insert(frame.end(),packet.begin(),packet.end());
    rtsp::Reader reader;reader.feed(std::span(frame).first(3));require(!reader.next(),"fragmented RTSP interleaved header");
    reader.feed(std::span(frame).subspan(3,11));require(!reader.next(),"fragmented owned RTSP RTP payload");
    reader.feed(std::span(frame).subspan(14));auto received=reader.next();require(received&&std::holds_alternative<rtsp::Interleaved>(*received),"actual RTSP frame");
    auto interleaved=std::get<rtsp::Interleaved>(*received);require(interleaved.channel==0&&interleaved.payload==packet,"exact interleaved channel/payload");
    exact(aggregate.feed(interleaved.payload),7,true,annex({vps,sps,pps,idr}));
    auto fragment=dec();
    require(!fragment.feed(pkt(65535,9,false,fu(idr,2,6,128))),"FU start");
    require(!fragment.feed(pkt(55,9,false,fu(idr,6,8,0),777)),"foreign SSRC ignored");
    require(!fragment.feed(pkt(0,9,false,fu(idr,6,12,0))),"FU sequence wrap");
    exact(fragment.feed(pkt(1,9,true,fu(idr,12,idr.size(),64))),9,true,annex({vps,sps,pps,idr}));
    require(!fragment.feed(pkt(2,10,true,trail,0x01020304,97)),"foreign payload ignored");
    exact(fragment.feed(pkt(2,10,true,trail)),10,false,annex({trail}));
    auto loss=dec();require(!loss.feed(pkt(1,1,false,fu(idr,2,6,128))),"loss start");
    require(!loss.feed(pkt(3,1,true,fu(idr,6,idr.size(),64)))&&loss.lost()>0,"missing FU");
    require(!loss.feed(pkt(4,2,true,trail)),"gap suppresses P");
    exact(loss.feed(pkt(5,3,true,idr)),3,true,annex({vps,sps,pps,idr}));
    loss.discontinuity();require(!loss.feed(pkt(6,4,true,trail)),"explicit discontinuity");
    exact(loss.feed(pkt(7,5,true,idr)),5,true,annex({vps,sps,pps,idr}));
    auto time=dec();require(!time.feed(pkt(1,1,false,fu(idr,2,6,128))),"timestamp start");
    require(!time.feed(pkt(2,2,true,fu(idr,6,idr.size(),64))),"timestamp split FU refused");
    exact(time.feed(pkt(3,3,true,idr)),3,true,annex({vps,sps,pps,idr}));
    require(!time.feed(pkt(4,3,true,idr)),"duplicate completed timestamp refused");
    require(!time.feed(pkt(5,4,true,trail)),"duplicate resets to IDR");
    for(auto b:{Bytes{0x80,1,0x80},Bytes{0x29,1,0x80},Bytes{0x28,9,0x80},Bytes{0x28,0,0x80},Bytes{0x28,2,0x80},Bytes{100,1,0x80},Bytes{0x28,1},Bytes{96,1,0,10,40,1,128},ap({idr}),ap({idr,trail}),ap({vps,vps,idr}),ap({idr,pps}),fu(idr,2,6,64),fu(idr,2,idr.size(),192),fu(idr,2,6,128)})bad_payload(b,"invalid HEVC header/AP/FU");
    wrong=sps;wrong.back()^=1;bad_payload(ap({wrong,idr}),"configuration change rejected");
    auto overflow=dec();Bytes filler(60000,255);filler[0]=76;filler[1]=1;filler.back()=128; // bounded opaque filler NAL
    for(unsigned i=1;i<=75;++i)require(!overflow.feed(pkt(i,42,false,filler)),"AU accumulating no output");
    require(overflow.lost()>0&&!overflow.feed(pkt(76,42,true,idr)),"AU overflow fail closed");
    exact(overflow.feed(pkt(77,43,true,idr)),43,true,annex({vps,sps,pps,idr}));
    auto huge=dec();Bytes frag(60000,255);frag[0]=98;frag[1]=1;frag[2]=128|20;
    require(!huge.feed(pkt(1,43,false,frag)),"large FU start");frag[2]=20;
    for(unsigned i=2;i<=37;++i)require(!huge.feed(pkt(i,43,false,frag)),"large FU no publication");
    require(huge.lost()>0,"fragmented NAL ceiling");
    auto count=dec();for(unsigned i=1;i<=2049;++i)require(!count.feed(pkt(i,44,false,Bytes{76,1,128})),"NAL count accumulating");
    require(count.lost()>0,"NAL count ceiling");
    std::cout<<"PASS actual independent libx265 Main8 64x48 IDR+P exact Annex B, explicit SDP; single/AP/FU wrap, SSRC/PT, marker/gap/reset, malformed/truncated/foreign/limits\n";
}
