#include "contour/rtsp_wire.hpp"
#include "contour/rtp_h265.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace contour::rtsp {
namespace{
constexpr std::size_t max_header=16384,max_body=512*1024;
[[noreturn]] void invalid(){throw std::runtime_error("RTSP/SDP: некорректный или неподдерживаемый ответ");}
std::string_view trim(std::string_view s){while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);while(!s.empty()&&(s.back()==' '||s.back()=='\t'))s.remove_suffix(1);return s;}
std::string lower(std::string_view s){std::string x(s);for(auto& c:x)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return x;}
bool safe(std::string_view s){return std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c>=127;});}
unsigned number(std::string_view s,unsigned cap){unsigned n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||ec!=std::errc{}||end!=s.data()+s.size()||n>cap)invalid();return n;}
std::string_view take(std::string_view& s,char separator){auto p=s.find(separator);auto v=s.substr(0,p);if(p==std::string_view::npos)s={};else s.remove_prefix(p+1);return v;}
Bytes b64(std::string_view s){
    if(s.empty()||s.size()>87384||s.size()%4)invalid();constexpr std::string_view table="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";Bytes out;
    for(std::size_t i=0;i<s.size();i+=4){
        unsigned v=0,pad=0;
        for(unsigned j=0;j<4;++j){auto c=s[i+j];if(c=='='){if(i+4!=s.size()||j<2)invalid();++pad;v<<=6;}else{if(pad)invalid();auto n=table.find(c);if(n==std::string_view::npos)invalid();v=(v<<6)|static_cast<unsigned>(n);}}
        if(pad>2||(pad==2&&(v&0xffff))||(pad==1&&(v&0xff)))invalid();
        out.push_back(static_cast<std::uint8_t>(v>>16));if(pad<2)out.push_back(static_cast<std::uint8_t>(v>>8));if(!pad)out.push_back(static_cast<std::uint8_t>(v));
    }return out;
}
}
Reader::Reader(bool sensitive):sensitive_(sensitive){if(sensitive_)pending_.reserve(max_header+max_body+65540);}
Reader::~Reader(){clear();}
void Reader::clear()noexcept{if(sensitive_)for(volatile auto& byte:pending_)byte=0;pending_.clear();}
void Reader::consume(std::size_t n){
    if(!sensitive_){pending_.erase(pending_.begin(),pending_.begin()+n);return;}
    std::move(pending_.begin()+n,pending_.end(),pending_.begin());
    for(std::size_t i=pending_.size()-n;i<pending_.size();++i){volatile auto* p=&pending_[i];*p=0;}
    pending_.resize(pending_.size()-n);
}
void Reader::feed(std::span<const std::uint8_t> b){if(b.size()>65536||b.size()>max_header+max_body+65540-pending_.size())invalid();pending_.insert(pending_.end(),b.begin(),b.end());}
std::optional<Frame> Reader::next(){
    if(pending_.empty())return {};
    if(pending_[0]=='$'){
        if(pending_.size()<4)return {};
        auto n=std::size_t(pending_[2])*256+pending_[3];if(!n)invalid();if(pending_.size()<n+4)return {};
        Interleaved f{pending_[1],Bytes(pending_.begin()+4,pending_.begin()+4+n)};consume(4+n);return Frame{std::move(f)};
    }
    std::string_view data(reinterpret_cast<const char*>(pending_.data()),pending_.size());
    constexpr std::string_view boundary="\r\n\r\n";auto finish=data.find(boundary);
    if(finish==std::string_view::npos){if(data.size()>max_header)invalid();return {};}
    if(finish>max_header)invalid();auto header=data.substr(0,finish);auto eol=header.find("\r\n");auto line=header.substr(0,eol);
    if(!line.starts_with("RTSP/1.0 ")||line.size()<13||line[12]!=' '||!safe(line))invalid();
    Response r;
    struct CleanResponse{Response& r;bool active;~CleanResponse(){if(active){for(auto& [key,value]:r.headers)for(volatile auto& c:value)c=0;for(volatile auto& c:r.body)c=0;}}} clean{r,sensitive_};
    r.status=number(line.substr(9,3),599);if(r.status<100)invalid();
    header=eol==std::string_view::npos?std::string_view{}:header.substr(eol+2);
    while(!header.empty()){
        eol=header.find("\r\n");line=header.substr(0,eol);header=eol==std::string_view::npos?std::string_view{}:header.substr(eol+2);
        auto colon=line.find(':');if(colon==std::string_view::npos||!colon||colon>64||r.headers.size()>=64)invalid();
        auto key=lower(line.substr(0,colon));if(std::any_of(key.begin(),key.end(),[](unsigned char c){return !(c>='a'&&c<='z')&&!(c>='0'&&c<='9')&&c!='-';}))invalid();
        auto v=trim(line.substr(colon+1));if(v.size()>8192||!safe(v)||!r.headers.emplace(key,v).second)invalid();
    }
    if(!r.headers.contains("cseq"))invalid();r.cseq=number(r.headers.at("cseq"),1000000);if(!r.cseq)invalid();
    unsigned n=r.headers.contains("content-length")?number(r.headers.at("content-length"),max_body):0;
    auto full=finish+4+n;if(data.size()<full)return {};r.body=std::string(data.substr(finish+4,n));consume(full);clean.active=false;return Frame{std::move(r)};
}
std::string Uri::string()const{return "rtsp://"+host+(port==554?"":":"+std::to_string(port))+target;}
Uri parse_uri(std::string_view s){
    if(!s.starts_with("rtsp://")||s.size()>2048)invalid();
    auto rest=s.substr(7);auto end=rest.find_first_of("/?");auto auth=rest.substr(0,end);bool explicit_port=auth.find(':')!=std::string_view::npos;
    auto parsed=local_device_url("http://"+std::string(rest));return {parsed.host,parsed.target,explicit_port?parsed.port:static_cast<unsigned short>(554)};
}
Uri resolve(const Uri& base,std::string_view ref){
    auto canonical=parse_uri(base.string());if(canonical.host!=base.host||canonical.port!=base.port||canonical.target!=base.target)invalid();
    if(ref=="*")return base;
    Uri next;
    if(ref.starts_with("rtsp://"))next=parse_uri(ref);
    else{
        if(ref.find("://")!=std::string_view::npos)invalid();
        auto parent=local_device_url("http://"+base.host+":"+std::to_string(base.port)+base.target);
        auto u=related_device_url(parent,ref);next={u.host,u.target,u.port};
    }
    if(next.host!=base.host||next.port!=base.port)invalid();return next;
}
bool scoped_path(std::string_view path)noexcept{
    if(path.empty()||path.size()>512||path.front()!='/'||path.starts_with("//"))return false;
    for(unsigned char c:path)if(c<33||c>126||c=='%'||c=='?'||c=='#'||c=='@'||c==92||c=='"'||c=='<'||c=='>'||c=='{'||c=='}'||c=='|'||c=='^'||c=='`'||c=='['||c==']')return false;
    path.remove_prefix(1);while(!path.empty()){auto segment=take(path,'/');if(segment=="."||segment=="..")return false;}
    return true;
}
Uri resolve_scoped(const Uri& base,std::string_view ref){
    if(!scoped_path(base.target)||ref.empty()||ref=="*")invalid();
    // Reject raw ambiguity BEFORE the ordinary parser normalizes a path.
    if(ref.starts_with("rtsp://")){
        const auto path=ref.find('/',7);if(path==std::string_view::npos||!scoped_path(ref.substr(path)))invalid();
    }else if(ref.starts_with("/")){if(!scoped_path(ref))invalid();}
    else {if(ref.size()>511||!scoped_path("/"+std::string(ref)))invalid();}
    auto next=resolve(base,ref);if(!scoped_path(next.target))invalid();return next;
}
static VideoTrack parse_video_sdp(const Uri& base,std::string_view sdp,VideoCodec codec,bool scoped){
    if(sdp.empty()||sdp.size()>max_body)invalid();
    struct Media{bool video=false;std::vector<unsigned> pts;std::map<unsigned,std::string> rtpmap,fmtp;std::string control;};
    std::vector<Media> all;std::size_t lines=0;std::string aggregate;bool version=false;
    while(!sdp.empty()){
        auto line=take(sdp,'\n');if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);if(line.empty())continue;
        if(++lines>4096||line.size()>8192||!safe(line)||line.size()<2||line[1]!='=')invalid();
        if(!version){if(line!="v=0")invalid();version=true;continue;}
        if(line.starts_with("v="))invalid();
        if(line.starts_with("m=")){
            if(all.size()>=32)invalid();auto x=line.substr(2);auto kind=take(x,' ');auto port=take(x,' ');auto proto=take(x,' ');(void)port;
            Media m;m.video=kind=="video"&&(proto=="RTP/AVP"||proto=="RTP/AVP/TCP");while(!x.empty()){auto a=take(x,' ');if(a.empty())continue;if(m.pts.size()>=32)invalid();m.pts.push_back(number(a,127));}all.push_back(std::move(m));continue;
        }
        if(all.empty()){if(line.starts_with("a=control:")){if(!aggregate.empty())invalid();aggregate=trim(line.substr(10));}continue;}auto& m=all.back();if(!m.video)continue;
        if(line.starts_with("a=control:")){if(!m.control.empty())invalid();m.control=trim(line.substr(10));}
        else if(line.starts_with("a=rtpmap:")||line.starts_with("a=fmtp:")){
            bool map=line.starts_with("a=rtpmap:");auto x=line.substr(map?9:7);auto id=number(take(x,' '),127);auto val=std::string(trim(x));auto& fields=map?m.rtpmap:m.fmtp;if(!fields.emplace(id,std::move(val)).second)invalid();
        }
    }
    if(scoped){
        unsigned candidates=0;
        for(const auto& m:all)if(m.video)for(auto pt:m.pts)
            if(pt>=96&&m.rtpmap.contains(pt)&&lower(m.rtpmap.at(pt))=="h264/90000")++candidates;
        if(candidates!=1)invalid(); // no ambiguous selected video track
    }
    for(auto& m:all)if(m.video)for(auto pt:m.pts){
        if(pt<96||!m.rtpmap.contains(pt)||lower(m.rtpmap.at(pt))!=(codec==VideoCodec::h265?"h265/90000":"h264/90000"))continue;
        if(m.control.empty()||m.control=="*")invalid();
        VideoTrack result{scoped?resolve_scoped(base,m.control):resolve(base,m.control),aggregate.empty()||aggregate=="*"?base:(scoped?resolve_scoped(base,aggregate):resolve(base,aggregate)),pt,0,{},{},codec,{}};
        if(m.fmtp.contains(pt)){
            std::string_view f=m.fmtp.at(pt);std::map<std::string,std::string> params;
            while(!f.empty()){auto item=trim(take(f,';'));if(item.empty())continue;auto equal=item.find('=');if(equal==std::string_view::npos)invalid();auto k=lower(trim(item.substr(0,equal)));if(!params.emplace(k,trim(item.substr(equal+1))).second)invalid();}
            if(codec==VideoCodec::h265){
                for(const auto& [k,v]:params){
                    if(k=="sprop-vps"||k=="sprop-sps"||k=="sprop-pps")continue;
                    if(k=="sprop-max-don-diff"||k=="sprop-depack-buf-nalus"||k=="sprop-depack-buf-bytes"||k=="profile-space"||k=="tier-flag"){if(number(v,0)!=0)invalid();}
                    else if(k=="profile-id"){if(number(v,1)!=1)invalid();}
                    else if(k=="tx-mode"){if(lower(v)!="srst")invalid();}
                    else if(k=="level-id"){auto n=number(v,153);if(n!=30&&n!=60&&n!=63&&n!=90&&n!=93&&n!=120&&n!=123&&n!=150&&n!=153)invalid();}
                    else invalid(); // unsupported parameters may require a different wire mode
                }
                if(!params.contains("sprop-vps")||!params.contains("sprop-sps")||!params.contains("sprop-pps"))invalid();
                result.vps=b64(params.at("sprop-vps"));result.sps=b64(params.at("sprop-sps"));result.pps=b64(params.at("sprop-pps"));
                if(!rtp::hevc_parameters(result.vps,result.sps,result.pps))invalid();return result;
            }
            if(params.contains("packetization-mode"))result.mode=number(params.at("packetization-mode"),1);
            if(params.contains("sprop-parameter-sets")){std::string_view v=params.at("sprop-parameter-sets");auto s=take(v,',');auto p=take(v,',');if(!v.empty())invalid();result.sps=b64(s);result.pps=b64(p);if(result.sps.empty()||result.pps.empty()||(result.sps.front()&31)!=7||(result.pps.front()&31)!=8||(result.sps.front()&0x80)||(result.pps.front()&0x80))invalid();}
        }if(codec==VideoCodec::h265)invalid();return result;
    }invalid();
}
VideoTrack parse_sdp(const Uri& base,std::string_view sdp){return parse_video_sdp(base,sdp,VideoCodec::h264,false);}
VideoTrack parse_sdp(const Uri& base,std::string_view sdp,VideoCodec codec){return parse_video_sdp(base,sdp,codec,false);}
VideoTrack parse_scoped_h264_sdp(const Uri& base,std::string_view sdp){if(!scoped_path(base.target))invalid();return parse_video_sdp(base,sdp,VideoCodec::h264,true);}
AudioTrack parse_g711_sdp(const Uri& base,std::string_view sdp,rtp::G711Law law,VideoCodec video_codec){
    if((law!=rtp::G711Law::pcmu&&law!=rtp::G711Law::pcma)||(video_codec!=VideoCodec::h264&&video_codec!=VideoCodec::h265))invalid();
    // Keep existing video parser/selection unchanged; explicit second track must
    // share the very same validated RTSP endpoint and aggregate URI.
    const auto video=parse_sdp(base,sdp,video_codec);
    struct Media{bool audio=false,supported=false,control_seen=false;std::vector<unsigned> pts;
        std::map<unsigned,std::string> maps,fmtp;std::string control;};
    std::vector<Media> all;std::string aggregate;bool aggregate_seen=false;
    while(!sdp.empty()){
        auto line=take(sdp,'\n');if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
        if(line.empty())continue;
        if(line.starts_with("m=")){
            auto x=line.substr(2);auto kind=take(x,' ');auto port=take(x,' ');auto proto=take(x,' ');
            Media m;m.audio=kind=="audio";
            if(m.audio){number(port,65535);m.supported=proto=="RTP/AVP"||proto=="RTP/AVP/TCP";
                while(!x.empty()){auto a=take(x,' ');if(a.empty())continue;auto pt=number(a,127);
                    if(std::find(m.pts.begin(),m.pts.end(),pt)!=m.pts.end())invalid();m.pts.push_back(pt);}
                if(m.pts.empty())invalid();}
            all.push_back(std::move(m));continue;
        }
        if(all.empty()){
            if(line.starts_with("a=control:")){if(aggregate_seen)invalid();aggregate_seen=true;aggregate=trim(line.substr(10));if(aggregate.empty())invalid();}
            else if(line.starts_with("a=rtpmap:")||line.starts_with("a=fmtp:"))invalid();
            continue;
        }
        auto& m=all.back();if(!m.audio)continue;
        if(line.starts_with("a=control:")){
            if(m.control_seen)invalid();m.control_seen=true;m.control=trim(line.substr(10));if(m.control.empty())invalid();
        }else if(line.starts_with("a=rtpmap:")||line.starts_with("a=fmtp:")){
            const bool mapping=line.starts_with("a=rtpmap:");auto rest=line.substr(mapping?9:7);
            auto pt=number(take(rest,' '),127);auto value=lower(trim(rest));
            if(value.empty()||std::find(m.pts.begin(),m.pts.end(),pt)==m.pts.end())invalid();
            auto& table=mapping?m.maps:m.fmtp;if(!table.emplace(pt,std::move(value)).second)invalid();
        }
    }
    const auto session=aggregate.empty()||aggregate=="*"?base:resolve(base,aggregate);
    if(session.string()!=video.aggregate.string())invalid();
    auto exact=[](const std::string& mapping,rtp::G711Law l){
        return l==rtp::G711Law::pcma?(mapping=="pcma/8000"||mapping=="pcma/8000/1"):
            (mapping=="pcmu/8000"||mapping=="pcmu/8000/1");
    };
    std::optional<AudioTrack> found;
    for(const auto& m:all)if(m.audio&&m.supported)for(auto pt:m.pts){
        auto it=m.maps.find(pt);bool mapped=it!=m.maps.end();
        auto encoding=mapped?std::string_view(it->second):std::string_view{};
        bool pcma=encoding=="pcma"||encoding.starts_with("pcma/");
        bool pcmu=encoding=="pcmu"||encoding.starts_with("pcmu/");
        // A static assignment cannot be relabelled, even if another candidate exists.
        if(pt==0||pt==8){if(mapped&&!exact(it->second,pt==8?rtp::G711Law::pcma:rtp::G711Law::pcmu))invalid();}
        else if(pcma||pcmu){if(pt<96||!exact(it->second,pcma?rtp::G711Law::pcma:rtp::G711Law::pcmu))invalid();}
        if(!rtp::g711_payload_type(law,pt))continue;
        if(pt>=96&&(!mapped||!exact(it->second,law)))continue;
        if(m.fmtp.contains(pt)||m.control.empty()||m.control=="*"||found)invalid();
        auto control=resolve(base,m.control);
        if(control.string()==video.control.string()||control.string()==session.string())invalid();
        found.emplace(AudioTrack{std::move(control),session,pt,law});
    }
    if(!found)invalid();return *found;
}
std::string session_id(std::string_view v){
    auto id=trim(take(v,';'));if(id.empty()||id.size()>128||std::any_of(id.begin(),id.end(),[](unsigned char c){return !((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.');}))invalid();return std::string(id);
}
bool transport_tcp(std::string_view v){return transport_tcp(v,TrackChannels::video);}
bool transport_tcp(std::string_view v,TrackChannels channels){
    if(channels!=TrackChannels::video&&channels!=TrackChannels::audio)return false;
    auto protocol=lower(trim(take(v,';')));if(protocol!="rtp/avp/tcp")return false;bool unicast=false,interleaved=false,ssrc=false,mode=false;
    while(!v.empty()){
        auto part=lower(trim(take(v,';')));if(part=="unicast"){if(unicast)return false;unicast=true;}
        else if(part==(channels==TrackChannels::audio?"interleaved=2-3":"interleaved=0-1")){if(interleaved)return false;interleaved=true;}
        else if(part.starts_with("ssrc=")){auto value=std::string_view(part).substr(5);if(ssrc||value.size()!=8||std::any_of(value.begin(),value.end(),[](char c){return !(c>='0'&&c<='9')&&!(c>='a'&&c<='f');}))return false;ssrc=true;}
        else if(part=="mode=play"||part=="mode=\"play\""){if(mode)return false;mode=true;}
        else return false; // no UDP, multicast, destination, source override
    }return unicast&&interleaved;
}
}
