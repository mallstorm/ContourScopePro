#include "contour/h264_sps.hpp"
#include <iostream>
#include <vector>
#include <cstdlib>
using namespace contour;
unsigned count=0;
void require(bool ok,const char* name){if(!ok){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}++count;}
int main(){
 // Independently generated 64x48 baseline fixture (libx264, solid red image).
 std::vector<std::uint8_t> sps{0x67,0x42,0xc0,0x0a,0xdc,0x47,0xb0,0x11,0x00,0x00,0x03,0x00,0x01,0x00,0x00,0x03,0x00,0x0a,0x8f,0x12,0x27,0x80};
 auto size=h264_sps_size(sps);require(size&&size->coded_width==64&&size->coded_height==48&&size->visible_width==64&&size->visible_height==48,"real SPS dimensions");
 std::vector<std::uint8_t> hd{0x67,0x64,0x10,0x28,0xac,0xb8,0x0f,0x00,0x44,0xfc,0xb8,0x08,0x80,0x00,0x00,0x03,0x00,0x80,0x00,0x00,0x03,0x01,0x42};
 auto h=h264_sps_size(hd);require(h&&h->coded_width==1920&&h->coded_height==1088&&h->visible_width==1920&&h->visible_height==1080,"real High 1080p cropping");
 std::vector<std::uint8_t> too_big{0x67,0x42,0xc0,0x32,0xdc,0x02,0x80,0x0b,0x5b,0x01,0x10,0x00,0x00,0x03,0x00,0x10,0x00,0x00,0x03,0x00,0x28,0xf1,0x83,0x38};require(!h264_sps_size(too_big),"real 1440p rejected before decoder");
 auto bad=sps;bad[3]=52;require(!h264_sps_size(bad),"level limit");
 bad=sps;bad[0]=0xe7;require(!h264_sps_size(bad),"forbidden bit");
 require(!h264_sps_size(std::span(sps).first(5)),"truncated SPS");
 bad=sps;bad[11]=4;require(!h264_sps_size(bad),"invalid emulation prevention");
 std::vector<std::uint8_t> au{0,0,0,1};au.insert(au.end(),sps.begin(),sps.end());au.insert(au.end(),{0,0,0,1,0x68,1,0,0,0,1,0x65,2});
 auto check=check_h264_annexb(au);require(check.valid&&check.has_sps,"Annex B check");
 require(!check_h264_annexb(std::vector<std::uint8_t>{0,0,1,0x67,0xff}).valid,"malformed SPS in AU");
 require(!check_h264_annexb(std::vector<std::uint8_t>{0x65,1}).valid,"missing start code");
 require(!check_h264_annexb(std::vector<std::uint8_t>{0,0,1,0x7c,1}).valid,"RTP header accidentally passed to decoder");
 for(unsigned i=0;i<4096;++i){std::vector<std::uint8_t> a{0x67,static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),0,0,0};h264_sps_size(a);}
 std::cout<<count<<" H264 SPS/Annex-B safety checks +4096 malformed passed\n";
}
