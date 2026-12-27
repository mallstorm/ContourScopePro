#include "contour/rfb.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>
namespace contour {
namespace {
using B=std::vector<std::uint8_t>;
void put16(B& b,unsigned v){if(v>65535)throw std::invalid_argument("RFB U16");b.push_back(static_cast<std::uint8_t>(v>>8));b.push_back(static_cast<std::uint8_t>(v));}
void put32(B& b,std::uint32_t v){for(int n=24;n>=0;n-=8)b.push_back(static_cast<std::uint8_t>(v>>n));}
unsigned get16(std::span<const std::uint8_t> data,std::size_t off){return (unsigned(data[off])<<8)|data[off+1];}
std::uint32_t get32(std::span<const std::uint8_t> data,std::size_t off){return (std::uint32_t(data[off])<<24)|(std::uint32_t(data[off+1])<<16)|(std::uint32_t(data[off+2])<<8)|data[off+3];}
void dimensions(unsigned w,unsigned h){if(!w||!h||w>4096||h>4096||std::uint64_t(w)*h>rfb_frame_limit)throw std::invalid_argument("RFB: предел размера экрана");}
void bounds(const RfbFrame& f,const RfbRect& r){dimensions(f.width,f.height);if(!r.width||!r.height||r.x>f.width||r.y>f.height||r.width>f.width-r.x||r.height>f.height-r.y||f.bgra.size()!=std::size_t(f.width)*f.height*4)throw std::invalid_argument("RFB: прямоугольник вне экрана");}
}
std::string rfb_version(std::string_view offer){
    if(offer.size()!=12||!offer.starts_with("RFB 003.")||offer.back()!='\n'||offer[8]<'0'||offer[8]>'9'||offer[9]<'0'||offer[9]>'9'||offer[10]<'0'||offer[10]>'9')throw std::invalid_argument("Несовместимая версия RFB");
    auto v=(offer[8]-'0')*100+(offer[9]-'0')*10+offer[10]-'0';if(v<3)throw std::invalid_argument("Требуется RFB 3.3 или новее");return v>=8?"RFB 003.008\n":v==7?"RFB 003.007\n":"RFB 003.003\n";
}
unsigned rfb_minor(std::string_view v){auto version=rfb_version(v);return unsigned(version[10]-'0');}
RfbRect rfb_rect(std::span<const std::uint8_t> d){if(d.size()!=12)throw std::invalid_argument("RFB: заголовок прямоугольника");return {get16(d,0),get16(d,2),get16(d,4),get16(d,6),static_cast<std::int32_t>(get32(d,8))};}
void RfbFrame::resize(unsigned w,unsigned h){dimensions(w,h);std::vector<std::uint8_t> next(std::size_t(w)*h*4,0);for(std::size_t pos=3;pos<next.size();pos+=4)next[pos]=255;width=w;height=h;bgra=std::move(next);has_pixels=false;}
void RfbFrame::raw(const RfbRect& r,std::span<const std::uint8_t> source){
    bounds(*this,r);if(r.encoding!=0||source.size()!=std::size_t(r.width)*r.height*4)throw std::invalid_argument("RFB: неполные пиксели");
    for(unsigned y=0;y<r.height;++y){auto off=(std::size_t(r.y+y)*width+r.x)*4;auto src=std::size_t(y)*r.width*4;
        std::memcpy(bgra.data()+off,source.data()+src,std::size_t(r.width)*4);for(std::size_t i=off+3,end=off+std::size_t(r.width)*4;i<end;i+=4)bgra[i]=255;}
    has_pixels=true;
}
void RfbFrame::copy(const RfbRect& r,unsigned sx,unsigned sy){
    bounds(*this,r);RfbRect source{sx,sy,r.width,r.height,1};bounds(*this,source);if(r.encoding!=1||!has_pixels)throw std::invalid_argument("RFB: CopyRect до получения пикселей");
    for(unsigned i=0;i<r.height;++i){unsigned y=r.y>sy?r.height-1-i:i;auto dest=(std::size_t(r.y+y)*width+r.x)*4,src=(std::size_t(sy+y)*width+sx)*4;std::memmove(bgra.data()+dest,bgra.data()+src,std::size_t(r.width)*4);}
}
std::vector<std::uint8_t> rfb_pixel_format(){return {0,0,0,0,32,24,0,1,0,255,0,255,0,255,16,8,0,0,0,0};}
std::vector<std::uint8_t> rfb_encodings(){B b{2,0};put16(b,3);put32(b,0);put32(b,1);put32(b,static_cast<std::uint32_t>(-223));return b;}
std::vector<std::uint8_t> rfb_update_request(unsigned w,unsigned h,bool incremental){dimensions(w,h);B b{3,static_cast<std::uint8_t>(incremental)};put16(b,0);put16(b,0);put16(b,w);put16(b,h);return b;}
std::vector<std::uint8_t> rfb_pointer(unsigned x,unsigned y,unsigned mask){if(mask>255)throw std::invalid_argument("RFB: mask");B b{5,static_cast<std::uint8_t>(mask)};put16(b,x);put16(b,y);return b;}
std::vector<std::uint8_t> rfb_key(std::uint32_t keysym,bool down){if(!keysym)throw std::invalid_argument("RFB: keysym");B b{4,static_cast<std::uint8_t>(down),0,0};put32(b,keysym);return b;}
std::uint8_t rfb_reverse_bits(std::uint8_t b){b=std::uint8_t((b>>4)|(b<<4));b=std::uint8_t(((b&0xcc)>>2)|((b&0x33)<<2));return std::uint8_t(((b&0xaa)>>1)|((b&0x55)<<1));}
}
