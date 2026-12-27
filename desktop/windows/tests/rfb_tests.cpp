#include "contour/rfb.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace contour;
using B=std::vector<std::uint8_t>;
int main(){unsigned n=0;try{
 auto need=[&](bool x,const char* why){++n;if(!x)throw std::runtime_error(why);};auto reject=[&](auto f,const char* why){bool bad=false;try{f();}catch(...){bad=true;}need(bad,why);};
 need(rfb_version("RFB 003.008\n")=="RFB 003.008\n"&&rfb_minor("RFB 003.007\n")==7&&rfb_minor("RFB 003.006\n")==3,"Versions");
 reject([]{rfb_version("RFB 004.008\n");},"Unknown major");reject([]{rfb_version("RFB 003.x08\n");},"invalid banner");
 RfbFrame frame;frame.resize(3,3);need(frame.bgra.size()==36&&!frame.has_pixels,"Frame reserved, not observed");
 B px={1,2,3,0,4,5,6,0,7,8,9,0,10,11,12,0};frame.raw({0,0,2,2,0},px);
 need(frame.has_pixels&&frame.bgra[0]==1&&frame.bgra[3]==255&&frame.bgra[12]==7,"Real BGR pixels");
 frame.copy({1,1,2,2,1},0,0);need(frame.bgra[16]==1&&frame.bgra[32]==10,"Overlapping copy");
 reject([&]{frame.raw({3,0,1,1,0},B{1,2,3,0});},"Invalid bounds");
 reject([&]{frame.raw({0,0,1,1,0},B{1,2,3});},"Truncated raw");
 reject([&]{frame.copy({0,0,1,1,1},3,0);},"Invalid source");
 reject([]{RfbFrame f;f.resize(4096,4096);},"Frame area cap");
 frame.resize(1,1);reject([&]{frame.copy({0,0,1,1,1},0,0);},"No copy before pixels");
 need(rfb_pixel_format().size()==20&&rfb_encodings()==B({2,0,0,3,0,0,0,0,0,0,0,1,255,255,255,33}),"Format and encodings");
 need(rfb_update_request(512,768,true)==B({3,1,0,0,0,0,2,0,3,0}),"Request");need(rfb_pointer(12,15,1)==B({5,1,0,12,0,15}),"Pointer");
 need(rfb_key(0xff0d,true)==B({4,1,0,0,0,0,255,13}),"Key press");need(rfb_reverse_bits(0x12)==0x48,"DES key bit reversal");
 auto r=rfb_rect(B{0,1,0,2,0,3,0,4,255,255,255,33});need(r.x==1&&r.y==2&&r.width==3&&r.height==4&&r.encoding==-223,"Signed encoding");
 reject([]{rfb_rect(B{1,2,3});},"Truncated rect");std::cout<<n<<" RFB checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
