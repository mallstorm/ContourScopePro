#include "contour/rtp_h264.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour::rtp {
namespace{
constexpr std::size_t max_au=4*1024*1024,max_nal=2*1024*1024,max_ps=65536;
std::uint16_t u16(std::span<const std::uint8_t> b,std::size_t i){return static_cast<std::uint16_t>((b[i]<<8)|b[i+1]);}
std::uint32_t u32(std::span<const std::uint8_t> b,std::size_t i){return (std::uint32_t(b[i])<<24)|(std::uint32_t(b[i+1])<<16)|(std::uint32_t(b[i+2])<<8)|b[i+3];}
void nal(Bytes& dst,std::span<const std::uint8_t> data){dst.insert(dst.end(),{0,0,0,1});dst.insert(dst.end(),data.begin(),data.end());}
bool parameter(std::span<const std::uint8_t> b,unsigned type){return !b.empty()&&b.size()<=max_ps&&!(b.front()&0x80)&&(b.front()&31)==type;}
}
std::optional<Packet> parse(std::span<const std::uint8_t> b){
    if(b.size()<12||b.size()>65535||(b[0]>>6)!=2)return {};
    auto offset=12u+4u*(b[0]&15);if(offset>b.size())return {};
    if(b[0]&0x10){if(b.size()-offset<4)return {};auto n=4u+4u*u16(b,offset+2);if(n>b.size()-offset)return {};offset+=n;}
    auto end=b.size();if(b[0]&0x20){auto pad=b.back();if(!pad||pad>end-offset)return {};end-=pad;}
    if(end<=offset)return {};
    return Packet{static_cast<std::uint8_t>(b[1]&127),(b[1]&128)!=0,u16(b,2),u32(b,4),u32(b,8),b.subspan(offset,end-offset)};
}
H264::H264(std::uint8_t type,bool sensitive):payload_type_(type),sensitive_(sensitive){if(type<96||type>127)throw std::invalid_argument("RTP H264: dynamic payload required");}
void H264::clear(Bytes& bytes)noexcept{if(sensitive_)for(volatile auto& byte:bytes)byte=0;bytes.clear();}
H264::~H264(){clear_unit();clear(sps_);clear(pps_);}
void H264::parameter_sets(std::span<const std::uint8_t> sps,std::span<const std::uint8_t> pps){
    if(!parameter(sps,7)||!parameter(pps,8))throw std::invalid_argument("RTP H264: invalid parameter set");if(sensitive_){clear(sps_);clear(pps_);}sps_.assign(sps.begin(),sps.end());pps_.assign(pps.begin(),pps.end());
}
void H264::clear_unit(){clear(au_);clear(fu_);clear(pending_sps_);clear(pending_pps_);idr_=vcl_=has_sps_=has_pps_=false;}
void H264::lose(){++lost_;clear_unit();need_idr_=true;drop_timestamp_=true;}
bool H264::append_nal(std::span<const std::uint8_t> b){
    if(b.empty()||b.size()>max_nal||b.size()+4>max_au-au_.size()||(b.front()&0x80))return false;
    auto type=b.front()&31;if(type==0||type>23)return false;
    if(type==7){if(!parameter(b,7))return false;if(sensitive_)clear(pending_sps_);pending_sps_.assign(b.begin(),b.end());has_sps_=true;}
    if(type==8){if(!parameter(b,8))return false;if(sensitive_)clear(pending_pps_);pending_pps_.assign(b.begin(),b.end());has_pps_=true;}
    if(type>=1&&type<=5)vcl_=true;if(type==5)idr_=true;
    nal(au_,b);return true;
}
std::optional<AccessUnit> H264::feed(std::span<const std::uint8_t> data){
    auto p=parse(data);
    if(!p||p->type!=payload_type_)return {};
    if(!ssrc_)ssrc_=p->ssrc;
    else if(*ssrc_!=p->ssrc)return {}; // selected stream only
    bool new_time=!timestamp_||*timestamp_!=p->timestamp;
    bool gap=expected_&&*expected_!=p->seq;
    if(gap){lose();}
    if(new_time){
        if(!au_.empty()||!fu_.empty()){lose();}
        timestamp_=p->timestamp;clear_unit();
        // A gap at the start of a new timestamp could have lost its first slice.
        drop_timestamp_=gap;
    }
    expected_=static_cast<std::uint16_t>(p->seq+1);
    if(drop_timestamp_)return {};
    auto b=p->payload;auto kind=b.front()&31;
    if((b.front()&0x80)||kind==0){lose();return {};}
    if(kind<=23){if(!fu_.empty()||!append_nal(b)){lose();return {};}}
    else if(kind==24){
        if(!fu_.empty()){lose();return {};}
        // Validate complete aggregate before applying any parameter set or access-unit data.
        std::size_t offset=1;std::vector<std::span<const std::uint8_t>> units;std::size_t total=0;
        while(offset<b.size()){
            if(b.size()-offset<2||units.size()>=1024){lose();return {};}
            auto n=u16(b,offset);offset+=2;if(!n||n>b.size()-offset){lose();return {};}
            auto unit=b.subspan(offset,n);auto type=unit.front()&31;
            if((unit.front()&0x80)||!type||type>23||(type==7&&n>max_ps)||(type==8&&n>max_ps)){lose();return {};}
            units.push_back(unit);total+=n+4;offset+=n;
        }
        if(units.empty()||total>max_au-au_.size()){lose();return {};}
        for(auto unit:units)if(!append_nal(unit)){lose();return {};}
    }else if(kind==28){
        if(b.size()<3){lose();return {};}
        auto h=b[1];auto type=h&31;bool start=(h&0x80)!=0,end=(h&0x40)!=0;
        if(!type||type>23||(h&0x20)||(start&&end)){lose();return {};}
        auto header=static_cast<std::uint8_t>((b[0]&0xe0)|type);
        if(start){if(!fu_.empty()){lose();return {};}fu_.push_back(header);}
        else if(fu_.empty()||fu_.front()!=header){lose();return {};}
        if(b.size()-2>max_nal-fu_.size()){lose();return {};}fu_.insert(fu_.end(),b.begin()+2,b.end());
        if(end){if(!append_nal(fu_)){lose();return {};}clear(fu_);}
    }else{lose();return {};} // non-interleaved mode only: no STAP-B/MTAP/FU-B
    if(!p->marker)return {};
    if(!fu_.empty()){lose();return {};}
    if(has_sps_){if(sensitive_)clear(sps_);sps_=std::move(pending_sps_);}if(has_pps_){if(sensitive_)clear(pps_);pps_=std::move(pending_pps_);}
    if(!vcl_){clear_unit();return {};}
    if(need_idr_&&!idr_){clear_unit();return {};}
    if(idr_){
        if(sps_.empty()||pps_.empty()){lose();return {};}
        Bytes prepend;
        if(!has_sps_||!has_pps_){nal(prepend,sps_);nal(prepend,pps_);}
        if(prepend.size()>max_au-au_.size()){clear(prepend);lose();return {};}
        if(!prepend.empty()){prepend.insert(prepend.end(),au_.begin(),au_.end());if(sensitive_)clear(au_);au_=std::move(prepend);}
        need_idr_=false;
    }
    AccessUnit result{std::move(au_),p->timestamp,idr_};clear_unit();return result;
}
}
