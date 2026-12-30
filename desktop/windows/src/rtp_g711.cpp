#include "contour/rtp_g711.hpp"
#include <stdexcept>
#include <utility>
namespace contour::rtp{
bool g711_payload_type(G711Law law,unsigned pt){
    return (law==G711Law::pcmu||law==G711Law::pcma)&&
        (pt==(law==G711Law::pcma?8u:0u)||(pt>=96&&pt<=127));
}
std::vector<std::int16_t> decode_g711(G711Law law,std::span<const std::uint8_t> b){
    if((law!=G711Law::pcma&&law!=G711Law::pcmu)||b.empty()||b.size()>g711_max_samples)
        throw std::invalid_argument("G.711 unsupported law or packet size");
    std::vector<std::int16_t> out;out.reserve(b.size());
    for(auto x:b){
        int value=0;
        if(law==G711Law::pcma){
            const auto a=static_cast<unsigned>(x^0x55u),seg=(a>>4)&7u;
            value=static_cast<int>((a&15u)<<4);
            if(seg==0)value+=8;
            else{value+=264;value<<=(seg-1);}
            if(!(a&128u))value=-value;
        }else{
            const auto u=static_cast<unsigned>(x^0xffu);
            value=static_cast<int>(((u&15u)<<3)+132u);
            value=(value<<((u>>4)&7u))-132;
            if(u&128u)value=-value;
        }
        out.push_back(static_cast<std::int16_t>(value));
    }
    return out;
}
G711::G711(G711Law law,unsigned pt):law_(law),pt_(static_cast<std::uint8_t>(pt)){
    if(!g711_payload_type(law,pt))throw std::invalid_argument("G.711 payload mapping");
}
std::optional<G711Block> G711::feed(std::span<const std::uint8_t> data){
    if(needs_reset_)return {};
    auto p=parse(data);
    // Fixed mono sender; no CSRC mixer, no payload substitution. Malformed and foreign
    // packets do not bind the track or alter the last confirmed timeline.
    if(!p||p->type!=pt_||(data[0]&15)||p->payload.size()>g711_max_samples)return {};
    if(ssrc_&&*ssrc_!=p->ssrc)return {};
    unsigned gap=0;std::uint32_t sample_gap=0;
    if(next_seq_){
        gap=static_cast<std::uint16_t>(p->seq-*next_seq_);
        if(gap>=32768)return {}; // duplicate/late or ambiguous older half-space
        if(gap>3000){needs_reset_=true;return {};}
        sample_gap=p->timestamp-*next_stamp_; // exact modular 32-bit clock
        if(sample_gap>480000||sample_gap<gap){needs_reset_=true;return {};}
    }
    // Decode only actual received samples. A gap marks discontinuity but inserts nothing.
    auto pcm=decode_g711(law_,p->payload);
    G711Block out{std::move(pcm),p->timestamp,p->ssrc,p->seq,p->marker,!ssrc_,gap,sample_gap};
    ssrc_=p->ssrc;next_seq_=static_cast<std::uint16_t>(p->seq+1);
    next_stamp_=p->timestamp+static_cast<std::uint32_t>(p->payload.size());
    return out;
}
}
