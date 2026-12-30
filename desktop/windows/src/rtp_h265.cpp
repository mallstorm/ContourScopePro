#include "contour/rtp_h265.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour::rtp {
namespace {
constexpr std::size_t max_au=4*1024*1024,max_nal=2*1024*1024,max_ps=65536;
constexpr unsigned max_count=2048;
[[noreturn]] void bad(){throw std::runtime_error("HEVC unsupported or malformed");}
unsigned kind(std::span<const std::uint8_t> b){return (b[0]>>1)&63;}
bool header(std::span<const std::uint8_t> b){
    return b.size()>=3 && !(b[0]&0x81) && !(b[1]&0xf8) && (b[1]&7)==1;
}
bool vcl(unsigned t){return t<=9||t==19||t==20;}
bool accepted(unsigned t){return vcl(t)||(t>=32&&t<=40);}
Bytes rbsp(std::span<const std::uint8_t> b,std::size_t cap){
    if(!header(b)||b.size()>cap)bad();
    Bytes r;r.reserve(b.size()-2);unsigned zeros=0;
    for(std::size_t i=2;i<b.size();++i){
        const auto c=b[i];
        if(zeros>=2&&c==3){if(i+1==b.size()||b[i+1]>3)bad();zeros=0;continue;}
        if(zeros>=2&&c<=2)bad();
        r.push_back(c);zeros=c==0?zeros+1:0;
    }
    if(r.empty()||r.back()==0)bad();
    return r;
}
struct Bits{
    std::span<const std::uint8_t> b;std::size_t pos=0;
    unsigned read(unsigned n){
        if(n>32||n>b.size()*8-pos)bad();
        unsigned v=0;while(n--){v=(v<<1)|((b[pos/8]>>(7-pos%8))&1u);++pos;}return v;
    }
    void tail(){if(read(1)!=1)bad();while(pos%8)if(read(1))bad();if(pos!=b.size()*8)bad();}
    int se(unsigned cap){auto n=ue(cap*2);return (n&1)?int((n+1)/2):-int(n/2);}
    unsigned ue(unsigned cap){unsigned z=0;while(!read(1)){if(++z>30)bad();}auto x=((1u<<z)-1)+read(z);if(x>cap)bad();return x;}
};
void profile(Bits& b){
    if(b.read(2)||b.read(1)||b.read(5)!=1)bad(); // general profile space 0, Main tier/profile only
    b.read(32);
    auto progressive=b.read(1),interlaced=b.read(1);b.read(1);auto frame_only=b.read(1);
    if(!progressive||interlaced||!frame_only)bad();
    // Main profile: reserved 43 bits are zero, final inbld flag may vary.
    if(b.read(32)||b.read(11))bad();b.read(1);
    auto level=b.read(8);
    if(level!=30&&level!=60&&level!=63&&level!=90&&level!=93&&level!=120&&level!=123&&level!=150&&level!=153)bad();
}
void vui(Bits& b){
    if(b.read(1)){if(b.read(8)==255){if(!b.read(16)||!b.read(16))bad();}}
    if(b.read(1))b.read(1);
    if(b.read(1)){b.read(3);b.read(1);if(b.read(1)){b.read(8);b.read(8);b.read(8);}}
    if(b.read(1)){b.ue(5);b.ue(5);}
    b.read(1);if(b.read(1))bad();b.read(1); // no field sequence
    if(b.read(1)){b.ue(960);b.ue(960);b.ue(544);b.ue(544);}
    if(b.read(1)){if(!b.read(32)||!b.read(32))bad();if(b.read(1))b.ue(1000000);if(b.read(1))bad();} // HRD not supported in this subset
    if(b.read(1)){b.read(1);b.read(1);b.read(1);b.ue(4095);b.ue(16);b.ue(16);b.ue(16);b.ue(16);}
}
bool equal(std::span<const std::uint8_t> a,const Bytes& b){return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin());}
void annex(Bytes& out,std::span<const std::uint8_t> b){out.insert(out.end(),{0,0,0,1});out.insert(out.end(),b.begin(),b.end());}
}
std::optional<HevcParameters> hevc_parameters(std::span<const std::uint8_t> v,
        std::span<const std::uint8_t> s,std::span<const std::uint8_t> p){
    try{
        if(!header(v)||kind(v)!=32||!header(s)||kind(s)!=33||!header(p)||kind(p)!=34)bad();
        auto vr=rbsp(v,max_ps),sr=rbsp(s,max_ps),pr=rbsp(p,max_ps);
        Bits vb{vr},sb{sr},pb{pr};HevcParameters q;
        q.vps_id=vb.read(4);
        if(vb.read(1)!=1||vb.read(1)!=1||vb.read(6)||vb.read(3)||vb.read(1)!=1||vb.read(16)!=0xffff)bad();
        profile(vb);
        // Required VPS ordering and single-layer setup; no multi-layer extension.
        vb.read(1);vb.ue(16);vb.ue(16);vb.ue(1000000);
        if(vb.read(6)||vb.ue(0)||vb.read(1)||vb.read(1))bad(); // no VPS timing/extension
        vb.tail();
        // SPS profile/format/dimensions/crop and linkage are required.
        if(sb.read(4)!=q.vps_id||sb.read(3)||sb.read(1)!=1)bad();profile(sb);
        q.sps_id=sb.ue(15);if(sb.ue(3)!=1)bad();
        q.width=sb.ue(1920);q.height=sb.ue(1088);
        if(q.width<16||q.height<16||(q.width&1)||(q.height&1))bad();
        unsigned l=0,r=0,t=0,b=0;
        if(sb.read(1)){l=sb.ue(960);r=sb.ue(960);t=sb.ue(544);b=sb.ue(544);}
        if((l+r)*2>=q.width||(t+b)*2>=q.height)bad();
        q.display_width=q.width-(l+r)*2;q.display_height=q.height-(t+b)*2;
        if(sb.ue(0)||sb.ue(0))bad(); // both luma/chroma depth exactly eight
        sb.ue(12);sb.read(1);auto dpb=sb.ue(16);if(sb.ue(16)>dpb)bad();sb.ue(1000000);
        // Require the first coding/transform block fields, not just a dimension prefix.
        auto cb=sb.ue(3);auto cb_diff=sb.ue(3);auto tb=sb.ue(3);auto tb_diff=sb.ue(3);
        if(cb+cb_diff>3||tb+tb_diff>4)bad();
        sb.ue(4);sb.ue(4);
        if(sb.read(1)&&sb.read(1))bad(); // custom scaling list not supported
        sb.read(1);sb.read(1);
        if(sb.read(1))bad(); // PCM coded blocks not supported
        // Short-term reference sets: only explicit (non-predicted) bounded sets.
        auto sets=sb.ue(64);
        for(unsigned i=0;i<sets;++i){
            if(i&&sb.read(1))bad();
            auto neg=sb.ue(16),pos=sb.ue(16);if(neg+pos>16)bad();
            for(unsigned j=0;j<neg+pos;++j){sb.ue(65535);sb.read(1);}
        }
        if(sb.read(1))bad(); // long-term references not supported
        sb.read(1);sb.read(1);
        if(sb.read(1))vui(sb);
        if(sb.read(1))bad(); // no SPS extension
        sb.tail();
        q.pps_id=pb.ue(63);if(pb.ue(15)!=q.sps_id)bad();
        pb.read(1);pb.read(1);pb.read(3);pb.read(1);pb.read(1);pb.ue(14);pb.ue(14);
        pb.se(51);pb.read(1);pb.read(1);
        if(pb.read(1))pb.ue(3); // CU QP delta depth
        pb.se(12);pb.se(12);pb.read(1);pb.read(1);pb.read(1);pb.read(1);
        if(pb.read(1))bad(); // tiles not supported
        pb.read(1); // entropy coding sync
        pb.read(1); // loop filter across slices
        if(pb.read(1)){pb.read(1);if(!pb.read(1)){pb.se(6);pb.se(6);}}
        if(pb.read(1))bad(); // custom PPS scaling list
        pb.read(1);pb.ue(4);pb.read(1);
        if(pb.read(1))bad(); // no PPS extension
        pb.tail();
        return q;
    }catch(...){return {};}
}
H265::H265(std::uint8_t pt,Bytes v,Bytes s,Bytes p):payload_type_(pt),vps_(std::move(v)),sps_(std::move(s)),pps_(std::move(p)){
    auto x=hevc_parameters(vps_,sps_,pps_);
    if(pt<96||pt>127||!x)bad();info_=*x;
}
void H265::clear_unit(){au_.clear();fu_.clear();nals_=sets_=slice_type_=0;idr_=vcl_=false;}
void H265::lose(){++lost_;clear_unit();need_idr_=true;drop_=true;}
bool H265::append(std::span<const std::uint8_t> b){
    if(!header(b)||b.size()>max_nal||b.size()+4>max_au-au_.size()||nals_>=max_count)return false;
    auto t=kind(b);if(!accepted(t))return false;
    // Immutable SDP chain: changed in-band configuration needs explicit new session.
    if(t>=32&&t<=34){auto flag=1u<<(t-32);if(vcl_||(sets_&flag)||!equal(b,t==32?vps_:t==33?sps_:pps_))return false;sets_|=flag;++nals_;return true;}
    // Never accept EOS/EOB or reserved semantics in this bounded stream subset.
    if(t==36||t==37)return false;
    if(vcl(t)){
        try{
            // Validate full EBSP escapes and inspect first-slice and exact PPS linkage.
            auto bytes=rbsp(b,max_nal);Bits bits{bytes};bool first=bits.read(1)!=0;
            const bool idr=t==19||t==20;
            if(idr)bits.read(1);
            if(bits.ue(63)!=info_.pps_id||first==vcl_||(vcl_&&t!=slice_type_))return false;
            vcl_=true;idr_=idr;slice_type_=t;
        }catch(...){return false;}
    }else {try{(void)rbsp(b,max_nal);}catch(...){return false;}}
    ++nals_;annex(au_,b);return true;
}
std::optional<AccessUnit> H265::feed(std::span<const std::uint8_t> data){
    auto p=parse(data);
    if(!p){if(ssrc_)lose();return {};}
    if(p->type!=payload_type_)return {};
    if(!ssrc_)ssrc_=p->ssrc;
    else if(*ssrc_!=p->ssrc)return {};
    const bool fresh=!timestamp_||*timestamp_!=p->timestamp;
    const bool gap=expected_&&*expected_!=p->seq;
    if(gap)lose();
    if(fresh){
        if(!au_.empty()||!fu_.empty()||nals_){lose();}
        timestamp_=p->timestamp;clear_unit();drop_=gap;closed_=false;
    }
    expected_=static_cast<std::uint16_t>(p->seq+1);
    if(!fresh&&closed_){lose();return {};}
    if(drop_)return {};
    auto b=p->payload;
    if(!header(b)){lose();return {};}
    auto t=kind(b);
    if(accepted(t)){if(!fu_.empty()||!append(b)){lose();return {};}}
    else if(t==48){
        if(!fu_.empty()){lose();return {};}
        std::size_t off=2;unsigned count=0;
        while(off<b.size()){
            if(b.size()-off<2){lose();return {};}
            auto n=std::size_t(b[off])*256+b[off+1];off+=2;
            if(n<3||n>b.size()-off||++count>max_count||!append(b.subspan(off,n))){lose();return {};}off+=n;
        }
        if(count<2){lose();return {};}
    }else if(t==49){
        if(b.size()<4){lose();return {};}
        auto h=b[2];auto type=h&63;bool start=(h&128)!=0,end=(h&64)!=0;
        if(!accepted(type)||(start&&end)){lose();return {};}
        auto first=static_cast<std::uint8_t>(type<<1);
        if(start){if(!fu_.empty()){lose();return {};}fu_={first,b[1]};}
        else if(fu_.empty()||fu_[0]!=first||fu_[1]!=b[1]){lose();return {};}
        if(b.size()-3>max_nal-fu_.size()){lose();return {};}
        fu_.insert(fu_.end(),b.begin()+3,b.end());
        if(end){if(!append(fu_)){lose();return {};}fu_.clear();}
    }else {lose();return {};} // PACI, reserved, DON, multi-layer not accepted
    if(!p->marker)return {};
    closed_=true;if(!fu_.empty()){lose();return {};}
    if(!vcl_){clear_unit();return {};}
    if(need_idr_&&!idr_){clear_unit();return {};}
    if(idr_){
        Bytes prefix;annex(prefix,vps_);annex(prefix,sps_);annex(prefix,pps_);
        if(prefix.size()>max_au-au_.size()){lose();return {};}
        prefix.insert(prefix.end(),au_.begin(),au_.end());au_=std::move(prefix);need_idr_=false;
    }
    AccessUnit out{std::move(au_),p->timestamp,idr_};clear_unit();return out;
}
}
