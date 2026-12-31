#include "contour/rtsp_wire.hpp"
#include "contour/camera_live_ticket.hpp"
#include <iostream>
#include <cstdlib>
using namespace contour::rtsp;
unsigned count=0;
void require(bool v,const char* why){if(!v){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* why){try{f();}catch(const std::exception&){++count;return;}require(false,why);}
void feed(Reader& r,std::string_view s){r.feed({reinterpret_cast<const std::uint8_t*>(s.data()),s.size()});}
int main(){
 Reader r;feed(r,"RTSP/1.0 200 OK\r\nCSeq: 1\r\nContent-Length: 3\r\n\r\nx");require(!r.next(),"fragmented body");feed(r,"yz");auto f=r.next();require(f&&std::get<Response>(*f).body=="xyz"&&std::get<Response>(*f).cseq==1,"response frame");
 r.feed(Bytes{'$',0,0});require(!r.next(),"fragmented RTP header");r.feed(Bytes{2,1,2});f=r.next();require(f&&std::get<Interleaved>(*f).payload==Bytes({1,2}),"interleaved frame");
 reject([]{Reader a;feed(a,"RTSP/1.0 200 OK\r\nCSeq: 1\r\nCSeq: 2\r\n\r\n");a.next();},"duplicate CSeq");
 reject([]{Reader a;feed(a,"RTSP/1.0 200 OK\r\nCSeq: 1\r\nContent-Length: 999999\r\n\r\n");a.next();},"oversize response");
 auto uri=parse_uri("rtsp://192.168.1.2:8554/live/");require(uri.port==8554&&resolve(uri,"trackID=1").string()=="rtsp://192.168.1.2:8554/live/trackID=1","track resolution");
 reject([&]{resolve(uri,"rtsp://192.168.1.3/live");},"foreign camera");
 reject([&]{resolve(uri,"rtsp://192.168.1.2:554/live");},"foreign port");
 reject([&]{resolve(uri,"http://192.168.1.2:8554/live");},"wrong scheme");
 reject([]{parse_uri("rtsp://user:pass@127.0.0.1/live");},"credential URL");
 std::string sdp="v=0\r\na=control:*\r\nm=audio 0 RTP/AVP 97\r\na=rtpmap:97 MPEG4-GENERIC/48000\r\nm=video 0 RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\na=fmtp:96 packetization-mode=1;sprop-parameter-sets=ZwE=,aAI=\r\na=control:trackID=1\r\n";
 auto t=parse_sdp(uri,sdp);require(t.payload_type==96&&t.mode==1&&t.sps==Bytes({0x67,1})&&t.pps==Bytes({0x68,2})&&t.control.string()=="rtsp://192.168.1.2:8554/live/trackID=1"&&t.aggregate.string()==uri.string(),"H264 SDP");
 reject([&]{parse_sdp(uri,"v=0\nm=video 0 RTP/AVP 96\na=rtpmap:96 H265/90000\na=control:track");},"H265 not supported");
 require(session_id("abc-123;timeout=60")=="abc-123"&&transport_tcp("RTP/AVP/TCP;unicast;interleaved=0-1;ssrc=12345678"),"session/transport");
 require(!transport_tcp("RTP/AVP;unicast;client_port=1-2")&&!transport_tcp("RTP/AVP/TCP;unicast;interleaved=0-1;destination=8.8.8.8")&&!transport_tcp("RTP/AVP/TCP;unicast;interleaved=0-1;mode=record"),"no external transport");
 reject([]{session_id("x\r\nInjected");},"session injection");
 require(scoped_path("/")&&scoped_path("/live/trackID=1")&&scoped_path("/"+std::string(511,'a')),"scoped explicit paths");
 for(auto path:{"","live","//other","/a/../b","/./x","/a/%2e","/a?token","/a#x","/a@x","/a\\b","/a b","/a\t","/a\"b","/a<","/a>","/a{","/a}","/a|","/a^","/a`","/a[","/a]"})require(!scoped_path(path),"scoped disallowed path");
 require(!scoped_path("/"+std::string(512,'a')),"scoped bounded path");
 require(resolve_scoped(uri,"trackID=1").target=="/live/trackID=1"&&resolve_scoped(uri,"rtsp://192.168.1.2:8554/live/").target=="/live/","scoped exact control");
 for(auto ref:{"../track","./track","/live/../track","rtsp://192.168.1.2:8554/live/../track","rtsp://192.168.1.3:8554/live","rtsp://192.168.1.2:554/live","track?token","track<bad","%2e","//other","*"})reject([&]{resolve_scoped(uri,ref);},"scoped rejected reference");
 require(parse_scoped_h264_sdp(uri,sdp).control.target=="/live/trackID=1","scoped only H264");
 auto unsafe=sdp;unsafe.replace(unsafe.find("trackID=1"),9,"../track");reject([&]{parse_scoped_h264_sdp(uri,unsafe);},"scoped SDP raw dot rejected");
 auto ambiguous=sdp+"m=video 0 RTP/AVP 98\r\na=rtpmap:98 H264/90000\r\na=control:trackID=2\r\n";reject([&]{parse_scoped_h264_sdp(uri,ambiguous);},"scoped ambiguous H264 refused");
 Reader sensitive(true);feed(sensitive,"RTSP/1.0 200 OK\r\nCSeq: 5\r\n\r\n");require(sensitive.next().has_value(),"sensitive reader real response");sensitive.feed(Bytes{'$',0,0});sensitive.clear();require(!sensitive.next(),"sensitive pending clear");
 using namespace contour;
 require(camera_live_credentials_valid(CameraLiveMode::none,"","")&&!camera_live_credentials_valid(CameraLiveMode::none,"user","")&&!camera_live_credentials_valid(CameraLiveMode::unspecified,"",""),"explicit None only, no default");
 require(camera_live_credentials_valid(CameraLiveMode::digest,"user","")&&camera_live_credentials_valid(CameraLiveMode::digest,"user","secret")&&!camera_live_credentials_valid(CameraLiveMode::digest,"","secret")&&!camera_live_credentials_valid(CameraLiveMode::digest,"x:y","secret")&&!camera_live_credentials_valid(CameraLiveMode::digest,"user","x\ny"),"explicit Digest bounded credentials");
 CameraLiveTicket ticket(100);require(ticket.can_probe(100)&&ticket.begin_auth(100)&&!ticket.begin_auth(100)&&ticket.finish_auth(100)&&ticket.authenticated()&&ticket.valid(101),"exact startup one-use and live observation");ticket.revoke();require(!ticket.valid(1)&&!ticket.finish_auth(1),"sticky revoke");
 for(unsigned bits=0;bits<32;++bits){auto bit=[&](unsigned i){return (bits&(1u<<i))!=0;};require(camera_live_native_current(bit(0),bit(1),bit(2),bit(3),bit(4))==(!bit(0)||bits==23),"active camera requires exact native client/lease/generation");}
 for(unsigned bits=0;bits<512;++bits){auto bit=[&](unsigned i){return (bits&(1u<<i))!=0;};require(camera_live_paint_allowed(bit(0),bit(1),bit(2),bit(3),bit(4),bit(5),bit(6),bit(7),bit(8))==(bits==479),"exact surface/owner/current/generation/lease/native pixel gate");}
 for(unsigned i=0;i<4096;++i){Reader a;try{a.feed(Bytes{static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),0,1,2});a.next();}catch(...){}}
 std::cout<<count<<" RTSP frame/SDP/session checks +4096 malformed passed\n";
}
