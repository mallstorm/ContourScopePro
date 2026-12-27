#include "contour/h264_sps.hpp"
#include <vector>
#include <stdexcept>
namespace contour {
namespace{
struct Bits{
    std::span<const std::uint8_t> data;std::size_t bit=0;
    unsigned read(unsigned n){if(n>32||n>data.size()*8-bit)throw std::runtime_error("SPS truncated");unsigned v=0;while(n--){v=(v<<1)|((data[bit/8]>>(7-bit%8))&1);++bit;}return v;}
    unsigned ue(unsigned limit){unsigned z=0;while(!read(1)){if(++z>30)throw std::runtime_error("SPS Golomb overflow");}
        auto value=((1u<<z)-1)+read(z);if(value>limit)throw std::runtime_error("SPS limit");return value;}
    int se(int limit){auto u=ue(static_cast<unsigned>(limit)*2);int n=(u&1)?int((u+1)/2):-int(u/2);if(n>limit||n< -limit)throw std::runtime_error("SPS signed limit");return n;}
};
void scaling(Bits& b,unsigned size){int last=8,next=8;for(unsigned i=0;i<size;++i){if(next){auto delta=b.se(255);next=(last+delta+256)%256;}if(next)last=next;}}
bool high(unsigned p){switch(p){case 100:case 110:case 122:case 244:case 44:case 83:case 86:case 118:case 128:case 138:case 139:case 134:case 135:return true;default:return false;}}
std::size_t start(std::span<const std::uint8_t> b,std::size_t i,std::size_t& code){
    for(;i+3<=b.size();++i)if(b[i]==0&&b[i+1]==0){
        if(b[i+2]==1){code=3;return i;}
        if(i+4<=b.size()&&b[i+2]==0&&b[i+3]==1){code=4;return i;}
    }code=0;return b.size();
}
}
std::optional<H264Size> h264_sps_size(std::span<const std::uint8_t> nal){
    try{
        if(nal.size()<5||nal.size()>65536||(nal[0]&0x80)||(nal[0]&31)!=7)return {};
        std::vector<std::uint8_t> rbsp;rbsp.reserve(nal.size());unsigned zeros=0;
        for(std::size_t i=1;i<nal.size();++i){auto c=nal[i];if(zeros>=2&&c==3){if(i+1>=nal.size()||nal[i+1]>3)return {};zeros=0;continue;}
            if(zeros>=2&&c<=2)return {};rbsp.push_back(c);zeros=c==0?zeros+1:0;}
        Bits b{rbsp};auto profile=b.read(8);auto constraint=b.read(8);auto level=b.read(8);if((constraint&3)||!level||level>51)return {};
        b.ue(31);unsigned chroma=1;
        if(high(profile)){chroma=b.ue(3);if(chroma>1)return {};if(b.ue(6)||b.ue(6))return {};b.read(1);if(b.read(1))for(unsigned i=0;i<8;++i)if(b.read(1))scaling(b,i<6?16:64);}
        else if(profile!=66&&profile!=77&&profile!=88)return {};
        b.ue(12);auto poc=b.ue(2);if(poc==0)b.ue(12);else if(poc==1){b.read(1);b.se(1000000);b.se(1000000);auto n=b.ue(255);for(unsigned i=0;i<n;++i)b.se(1000000);}
        b.ue(16);b.read(1);auto w=(b.ue(119)+1)*16;auto h=(b.ue(67)+1)*16;bool progressive=b.read(1)!=0;
        if(!progressive){h*=2;b.read(1);}b.read(1);
        if(w>1920||h>1088||w<16||h<16)return {};
        unsigned left=0,right=0,top=0,bottom=0;
        if(b.read(1)){left=b.ue(960);right=b.ue(960);top=b.ue(544);bottom=b.ue(544);}
        const unsigned sx=chroma==1?2:1,sy=(chroma==1?2:1)*(progressive?1:2);
        auto cx=(left+right)*sx,cy=(top+bottom)*sy;if(cx>=w||cy>=h)return {};
        return H264Size{w,h,w-cx,h-cy};
    }catch(...){return {};}
}
H264AccessCheck check_h264_annexb(std::span<const std::uint8_t> input){
    if(input.empty()||input.size()>4*1024*1024)return{false,false};
    H264AccessCheck out;std::size_t code=0;auto pos=start(input,0,code);if(pos!=0)return{false,false};unsigned count=0;
    while(pos<input.size()){
        if(++count>2048)return{false,out.has_sps};auto begin=pos+code;std::size_t next_code=0;auto next=start(input,begin,next_code);
        if(begin>=next)return{false,out.has_sps};auto nal=input.subspan(begin,next-begin);if(nal[0]&0x80)return{false,out.has_sps};
        auto type=nal[0]&31;if(type==0||type>23)return{false,out.has_sps};
        if(type==7){if(!h264_sps_size(nal))return{false,true};out.has_sps=true;}
        pos=next;code=next_code;
    }return out;
}
}
