#include "contour/rfb.hpp"
#include "contour/rfb_live_ticket.hpp"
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
 reject([]{rfb_rect(B{1,2,3});},"Truncated rect");// Explicit no-default mode, password only for the selected classic mode.
 need(!rfb_live_credentials_valid(RfbLiveMode::unspecified,"")&&!rfb_live_credentials_valid(RfbLiveMode::unspecified,"secret"),"Unspecified mode refuses");
 need(rfb_live_credentials_valid(RfbLiveMode::none,"")&&!rfb_live_credentials_valid(RfbLiveMode::none,"x"),"None has no credential");
 need(rfb_live_credentials_valid(RfbLiveMode::classic,"x")&&rfb_live_credentials_valid(RfbLiveMode::classic,"12345678")&&!rfb_live_credentials_valid(RfbLiveMode::classic,"")&&!rfb_live_credentials_valid(RfbLiveMode::classic,"123456789")&&!rfb_live_credentials_valid(RfbLiveMode::classic,"a\n")&&!rfb_live_credentials_valid(RfbLiveMode::classic,"\xC3\xA9"),"Classic exact bounded printable ASCII");
 RfbLiveTicket draft(100);need(draft.can_probe(99)&&draft.begin_auth(100)&&!draft.begin_auth(100)&&!draft.can_probe(100)&&draft.finish_auth(100)&&draft.authenticated()&&draft.valid(101),"One-use active session");
 draft.revoke();need(!draft.valid(1)&&!draft.finish_auth(1)&&!draft.begin_auth(1),"Sticky revoke no reconnect");
 RfbLiveTicket late(100);need(late.begin_auth(99)&&!late.finish_auth(101)&&!late.valid(101),"Late native completion denied");
 RfbLiveTicket closed(100);need(closed.begin_auth(99),"Consumed start");closed.revoke();need(!closed.finish_auth(100),"Late completion after owner close denied");
 for(unsigned mask=0;mask<512;++mask)need(rfb_live_paint_allowed(mask&1,mask&2,mask&4,mask&8,mask&16,mask&32,mask&64,mask&128,mask&256)==(mask==223),"Exact HWND/owner visible active lease/ready frame and no control");
 std::cout<<n<<" RFB checks passed; live one-use mode and 512 surface/owner paint gates\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
