#include "contour/rtp_h264.hpp"
#include <iostream>
#include <cstdlib>
using namespace contour::rtp;
unsigned count=0;
void require(bool v,const char* name){if(!v){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}++count;}
Bytes pkt(unsigned seq,unsigned ts,bool marker,Bytes payload,unsigned ssrc=7,unsigned type=96){
    Bytes b{0x80,static_cast<std::uint8_t>((marker?128:0)|type),static_cast<std::uint8_t>(seq>>8),static_cast<std::uint8_t>(seq),static_cast<std::uint8_t>(ts>>24),static_cast<std::uint8_t>(ts>>16),static_cast<std::uint8_t>(ts>>8),static_cast<std::uint8_t>(ts),static_cast<std::uint8_t>(ssrc>>24),static_cast<std::uint8_t>(ssrc>>16),static_cast<std::uint8_t>(ssrc>>8),static_cast<std::uint8_t>(ssrc)};b.insert(b.end(),payload.begin(),payload.end());return b;
}
int main(){
 auto b=pkt(65535,12345,true,{0x65,1});auto p=parse(b);require(p&&p->seq==65535&&p->timestamp==12345&&p->marker&&p->payload[0]==0x65,"RTP header");
 b[0]=0xa0;b.push_back(0);b.push_back(2);p=parse(b);require(p&&p->payload.size()==2,"padding");
 b.back()=40;require(!parse(b),"padding invalid");
 b=pkt(1,2,true,{0x61});b[0]=0x91;b.insert(b.begin()+12,{0,0,0,1,0x10,0,0,1,1,2,3,4});p=parse(b);require(p&&p->payload.size()==1&&p->payload[0]==0x61,"CSRC extension");
 b[18]=0xff;require(!parse(b),"extension overflow");
 H264 h(96);h.parameter_sets(Bytes{0x67,1},Bytes{0x68,2});
 require(!h.feed(pkt(65534,1,true,{0x61,0})),"wait for IDR");
 require(!h.feed(pkt(65535,2,false,{0x7c,0x85,1,2})),"FU start");
 auto a=h.feed(pkt(0,2,true,{0x7c,0x45,3,4}));require(a&&a->idr&&a->annexb==Bytes({0,0,0,1,0x67,1,0,0,0,1,0x68,2,0,0,0,1,0x65,1,2,3,4}),"FU wrap and prepend");
 a=h.feed(pkt(1,3,true,{0x61,9}));require(a&&!a->idr&&a->annexb==Bytes({0,0,0,1,0x61,9}),"P frame");
 require(!h.feed(pkt(2,4,false,{0x7c,0x85,1})),"fragment start");
 require(!h.feed(pkt(4,4,true,{0x7c,0x45,2}))&&h.lost()>0,"gap drops AU");
 require(!h.feed(pkt(5,5,true,{0x61,7})),"wait after loss");
 a=h.feed(pkt(6,6,true,{0x78,0,2,0x67,3,0,2,0x68,4,0,2,0x65,5}));require(a&&a->annexb==Bytes({0,0,0,1,0x67,3,0,0,0,1,0x68,4,0,0,0,1,0x65,5}),"STAP with params");
 require(!h.feed(pkt(7,7,true,{0x78,0,10,0x65})),"malformed STAP");
 require(!h.feed(pkt(8,8,true,{0x65,0},8)),"other SSRC");
 require(!h.feed(pkt(8,8,true,{0x65,0},7,97)),"other payload");
 a=h.feed(pkt(8,8,true,{0x65,6}));require(a&&a->annexb[5]==3&&a->annexb[11]==4,"recover cached sets");
 require(!h.feed(pkt(9,9,true,{0x7c,0x85,1})),"marker before FU end");
 require(!h.feed(pkt(10,10,true,{0x7c,0xc5,1})),"invalid FU flags");
 for(unsigned i=0;i<4096;++i){auto malformed=pkt(i,i,true,{static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4)});h.feed(malformed);}
 std::cout<<count<<" RTP/H264 fragmentation and loss regression checks +4096 malformed passed\n";
}
