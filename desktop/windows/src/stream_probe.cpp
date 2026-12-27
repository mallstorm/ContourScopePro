#include "contour/stream_probe.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <stdexcept>
#include <cctype>
namespace contour {
namespace {
using Bytes=std::span<const unsigned char>;
std::string lower(std::string s){for(auto& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}
void valid_ref(const std::string& s){
    if(s.empty()||s.size()>4096||s.find_first_of("#|")!=std::string::npos||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<=32||c>=127||c=='\\';}))throw std::invalid_argument("Недопустимая ссылка HLS");
}
std::uint64_t number(std::string_view s,std::uint64_t max){
    std::uint64_t n{};auto [p,ec]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||ec!=std::errc{}||p!=s.data()+s.size()||n>max)throw std::invalid_argument("Неверное число в HLS");return n;
}
double duration(std::string_view s){auto comma=s.find(',');s=s.substr(0,comma);double n=0;auto [p,ec]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(s.empty()||ec!=std::errc{}||p!=s.data()+s.size()||!std::isfinite(n)||n<=0||n>86400)throw std::invalid_argument("Неверная длительность HLS");return n;
}
std::map<std::string,std::string> attrs(std::string_view s){
    std::map<std::string,std::string> out;
    while(!s.empty()){
        auto eq=s.find('=');if(eq==std::string_view::npos||!eq)throw std::invalid_argument("Неверный атрибут HLS");
        auto key=trim(std::string(s.substr(0,eq)));if(key.empty()||key.size()>48||!std::all_of(key.begin(),key.end(),[](unsigned char c){return (c>='A'&&c<='Z')||std::isdigit(c)||c=='-';}))throw std::invalid_argument("Неверное имя атрибута HLS");
        s.remove_prefix(eq+1);std::string value;
        if(s.starts_with("\"")){s.remove_prefix(1);auto end=s.find('"');if(end==std::string_view::npos)throw std::invalid_argument("Незакрытая строка HLS");value=std::string(s.substr(0,end));s.remove_prefix(end+1);}
        else{auto comma=s.find(',');value=trim(std::string(s.substr(0,comma)));s=comma==std::string_view::npos?std::string_view{}:s.substr(comma);}
        if(value.empty()||value.size()>4096||!out.emplace(key,value).second||out.size()>64)throw std::invalid_argument("Некорректный атрибут HLS");
        if(!s.empty()){if(s.front()!=',')throw std::invalid_argument("Неверный разделитель HLS");s.remove_prefix(1);}
    }return out;
}
std::string get(const std::map<std::string,std::string>& a,const char* key){auto i=a.find(key);return i==a.end()?std::string{}:i->second;}
std::size_t sync_offset(Bytes d){if(d.size()<3*188)return std::string::npos;auto end=std::min<std::size_t>(2048,d.size()-2*188);for(std::size_t i=0;i<end;++i)if(d[i]==0x47&&d[i+188]==0x47&&d[i+376]==0x47)return i;return std::string::npos;}
std::uint32_t mpeg_crc(Bytes data){std::uint32_t crc=0xffffffffu;for(auto x:data){crc^=std::uint32_t(x)<<24;for(int i=0;i<8;++i)crc=(crc&0x80000000u)?(crc<<1)^0x04c11db7u:crc<<1;}return crc;}
unsigned word(Bytes b,std::size_t p){return (unsigned(b[p])<<8)|b[p+1];}
std::vector<std::vector<unsigned char>> sections(Bytes data,std::size_t offset,unsigned pid){
    std::vector<std::vector<unsigned char>> result;std::vector<unsigned char> pending;int last=-1;
    auto drain=[&]{while(!pending.empty()&&result.size()<32){
        if(pending[0]==0xff){pending.clear();return;}if(pending.size()<3)return;
        auto len=3+((pending[1]&15u)<<8)+pending[2];if(len<7||len>1024){pending.clear();return;}if(pending.size()<len)return;
        Bytes s(pending.data(),len);if(mpeg_crc(s)==0)result.emplace_back(s.begin(),s.end());pending.erase(pending.begin(),pending.begin()+len);
    }};
    auto append=[&](Bytes part){if(pending.size()+part.size()>2048){pending.clear();return;}pending.insert(pending.end(),part.begin(),part.end());drain();};
    for(std::size_t pos=offset;pos+188<=data.size()&&result.size()<32;pos+=188){
        auto p=data.subspan(pos,188);if(p[0]!=0x47)break;if((((p[1]&31u)<<8)|p[2])!=pid)continue;
        if(p[1]&0x80){pending.clear();last=-1;continue;}
        unsigned af=(p[3]>>4)&3;if(!(af&1))continue;auto cc=int(p[3]&15);bool start=(p[1]&0x40)!=0;
        if(last==cc)continue;if(last>=0&&cc!=((last+1)&15))pending.clear();last=cc;
        std::size_t begin=4;if(af&2){begin+=1+p[4];if(begin>=188)continue;}
        auto payload=p.subspan(begin);if(start){if(payload.empty())continue;auto pointer=std::size_t(payload[0]);if(pointer+1>payload.size()){pending.clear();continue;}
            if(!pending.empty())append(payload.subspan(1,pointer));pending.clear();append(payload.subspan(1+pointer));
        }else if(!pending.empty())append(payload);
    }return result;
}
void codecs_for(unsigned t,Bytes descriptors,TsStreamInfo& info){
    if(info.video.empty()){switch(t){case 0x01:info.video="MPEG-1";break;case 0x02:info.video="MPEG-2";break;case 0x10:info.video="MPEG-4";break;case 0x1b:info.video="H.264";break;case 0x24:info.video="H.265 (HEVC)";break;case 0x33:info.video="H.266";break;}}
    if(info.audio.empty()){switch(t){case 0x03:case 0x04:info.audio="MPEG Audio";break;case 0x0f:case 0x11:info.audio="AAC";break;case 0x81:info.audio="AC-3";break;case 0x87:info.audio="E-AC-3";break;case 0x06:
        for(std::size_t p=0;p+2<=descriptors.size();){auto tag=descriptors[p],n=descriptors[p+1];p+=2;if(p+n>descriptors.size())break;if(tag==0x6a)info.audio="AC-3";if(tag==0x7a)info.audio="E-AC-3";p+=n;}break;}}
}
}
HlsManifest parse_hls_manifest(const std::string& input){
    if(input.empty()||input.size()>stream_probe_limit||input.find('\0')!=std::string::npos)throw std::invalid_argument("HLS: предел 256 КБ");
    try{(void)Json(input).dump();}catch(...){throw std::invalid_argument("HLS должен быть UTF-8");}
    std::string_view data=input;if(data.starts_with("\xEF\xBB\xBF"))data.remove_prefix(3);
    HlsManifest m;bool header=false,target=false,media=false,encrypted=false,map=false,range=false,gap=false,sequence_seen=false;std::optional<HlsVariant> variant;std::optional<double> length;
    while(!data.empty()){
        auto end=data.find('\n');auto line=trim(std::string(data.substr(0,end)));data=end==std::string_view::npos?std::string_view{}:data.substr(end+1);
        if(line.empty())continue;if(!header){if(line!="#EXTM3U")throw std::invalid_argument("Не HLS манифест");header=true;continue;}
        if(line.starts_with("#EXT-X-STREAM-INF:")){
            if(variant||length||media)throw std::invalid_argument("Смешанный или неполный HLS");m.master=true;auto a=attrs(std::string_view(line).substr(18));auto bw=number(get(a,"BANDWIDTH"),1000000000);if(!bw)throw std::invalid_argument("HLS: BANDWIDTH отсутствует");
            auto res=get(a,"RESOLUTION"),codecs=get(a,"CODECS");if(!res.empty()){auto x=res.find('x');if(x==std::string::npos||!number(std::string_view(res).substr(0,x),16384)||!number(std::string_view(res).substr(x+1),16384))throw std::invalid_argument("Некорректное разрешение HLS");}
            if(codecs.size()>256)throw std::invalid_argument("Слишком длинный список кодеков");variant=HlsVariant{"",res,codecs,bw};continue;
        }
        if(line.starts_with("#EXTINF:")){if(m.master||length)throw std::invalid_argument("Смешанный или неполный сегмент HLS");length=duration(std::string_view(line).substr(8));media=true;continue;}
        if(line.starts_with("#EXT-X-TARGETDURATION:")){target=number(std::string_view(line).substr(22),86400)>0;media=true;continue;}
        if(line.starts_with("#EXT-X-MEDIA-SEQUENCE:")){if(sequence_seen||!m.segments.empty())m.record_unsupported=true;sequence_seen=true;m.sequence=number(std::string_view(line).substr(22),UINT64_MAX);media=true;continue;}
        if(line.starts_with("#EXT-X-KEY:")||line.starts_with("#EXT-X-SESSION-KEY:")){auto a=attrs(std::string_view(line).substr(line.find(':')+1));auto method=get(a,"METHOD");if(method.empty())throw std::invalid_argument("Ключ HLS без METHOD");encrypted=method!="NONE";m.encrypted|=encrypted;continue;}
        if(line=="#EXT-X-DISCONTINUITY"||line.starts_with("#EXT-X-SKIP:")||(line.starts_with("#EXT-X-DISCONTINUITY-SEQUENCE:")&&trim(line.substr(30))!="0")){m.record_unsupported=true;continue;}
        if(line.starts_with("#EXT-X-MAP:")){map=true;continue;}
        if(line.starts_with("#EXT-X-BYTERANGE:")){range=true;continue;}
        if(line=="#EXT-X-GAP"){gap=true;continue;}
        if(line=="#EXT-X-ENDLIST"){m.live=false;continue;}
        if(line.starts_with("#EXT-X-PART:")){m.has_parts=true;media=true;continue;}
        if(line.starts_with("#EXT-X-MEDIA:")){auto a=attrs(std::string_view(line).substr(13));if(get(a,"TYPE")=="AUDIO"&&!get(a,"URI").empty())m.external_audio=true;continue;}
        if(line[0]=='#')continue;
        valid_ref(line);
        if(variant){if(m.variants.size()>=128)throw std::invalid_argument("Предел вариантов HLS");variant->reference=line;m.variants.push_back(std::move(*variant));variant.reset();}
        else if(length){if(!m.live)m.record_unsupported=true;if(m.segments.size()>=4096)throw std::invalid_argument("Предел сегментов HLS");m.segments.push_back({line,*length,encrypted,range,gap,map});length.reset();range=gap=false;}
        else throw std::invalid_argument("HLS: URI без описания");
    }
    if(!header||variant||length||(m.master&&(media||m.variants.empty()))||(!m.master&&(!target||(!media&&!m.has_parts))))throw std::invalid_argument("Неполный или не-HLS манифест");
    if(m.sequence>UINT64_MAX-m.segments.size())m.record_unsupported=true;
    return m;
}
bool complete_clear_ts(std::span<const unsigned char> data){
    if(data.empty()||data.size()%ts_packet_size)return false;
    for(std::size_t pos=0;pos<data.size();pos+=ts_packet_size){
        auto packet=data.subspan(pos,ts_packet_size);
        // Transport error, scrambling, invalid adaptation control, invalid adaptation length.
        if(packet[0]!=0x47||(packet[1]&0x80)||(packet[3]&0xc0)||!(packet[3]&0x30))return false;
        if((packet[3]&0x20)&&(packet[4]>183||((packet[3]&0x10)&&packet[4]>=183)))return false;
    }return true;
}
void validate_record_manifest(const HlsManifest& m){
    if(m.encrypted||m.external_audio||m.record_unsupported)throw std::invalid_argument("HLS: защита, отдельный звук или разрыв временной шкалы; запись запрещена");
    if(!m.master&&(m.segments.empty()||std::any_of(m.segments.begin(),m.segments.end(),[](const auto& s){return s.encrypted||s.has_map||s.byte_range||s.gap;})))throw std::invalid_argument("HLS: только целые незашифрованные TS-сегменты без пропусков");
}
std::size_t first_unrecorded_segment(const HlsManifest& m,std::optional<std::uint64_t> next){
    if(!next)return 0;
    if(*next<m.sequence||*next>m.sequence+m.segments.size())throw std::invalid_argument("Прямой эфир: потеря или сброс нумерации сегментов");
    return static_cast<std::size_t>(*next-m.sequence);
}
std::optional<Url> same_origin_stream_ref(const Url& from,std::string_view reference){
    auto r=trim(std::string(reference));try{valid_ref(r);std::string raw;
        auto lowered=lower(r);if(lowered.starts_with("http://")||lowered.starts_with("https://"))raw=r;else if(r.starts_with("//"))raw=from.scheme+":"+r;else if(r.starts_with("/"))raw=from.origin()+r;
        else{auto colon=r.find(':'),boundary=r.find_first_of("/?");if(colon!=std::string::npos&&(boundary==std::string::npos||colon<boundary))return {};auto base=from.path.substr(0,from.path.find('?'));if(r.starts_with("?"))raw=from.origin()+base+r;else raw=from.origin()+base.substr(0,base.find_last_of('/')+1)+r;}
        auto url=Url::parse(raw);if(url.origin()!=from.origin())return {};
        auto q=url.path.find('?');auto path=url.path.substr(0,q);auto query=q==std::string::npos?std::string{}:url.path.substr(q);
        auto low=lower(path);if(low.find("%2e")!=std::string::npos||low.find("%2f")!=std::string::npos||low.find("%5c")!=std::string::npos)return {};
        std::vector<std::string> parts;std::size_t start=1;while(start<=path.size()){auto end=path.find('/',start);if(end==std::string::npos)end=path.size();auto part=path.substr(start,end-start);if(part==".."){if(parts.empty())return {};parts.pop_back();}else if(part!=".")parts.push_back(std::move(part));if(end==path.size())break;start=end+1;}
        url.path="/";for(std::size_t i=0;i<parts.size();++i){if(i)url.path+="/";url.path+=parts[i];}url.path+=query;return url;
    }catch(...){return {};}
}
std::pair<std::string,std::string> hls_codec_names(std::string codecs){
    auto text=lower(std::move(codecs));std::string v,a;std::size_t start=0;
    while(start<text.size()){auto end=text.find(',',start);if(end==std::string::npos)end=text.size();auto c=trim(text.substr(start,end-start));
        if(c.starts_with("avc1")||c.starts_with("avc3"))v="H.264";else if(c.starts_with("hvc1")||c.starts_with("hev1"))v="H.265 (HEVC)";else if(c.starts_with("av01"))v="AV1";else if(c.starts_with("vp09"))v="VP9";
        else if(c.starts_with("mp4a.40.34")||c.starts_with("mp4a.69")||c.starts_with("mp4a.6b"))a="MP3";else if(c.starts_with("mp4a"))a="AAC";else if(c.starts_with("ac-3"))a="AC-3";else if(c.starts_with("ec-3"))a="E-AC-3";else if(c.starts_with("opus"))a="Opus";start=end+1;
    }return {v,a};
}
TsStreamInfo inspect_ts(Bytes data){
    TsStreamInfo out;auto offset=sync_offset(data);if(offset==std::string::npos)return out;out.sync=true;
    unsigned pmt=0,service=0;for(const auto& raw:sections(data,offset,0)){Bytes s(raw);if(s[0]!=0||s.size()<12||!(s[5]&1))continue;
        for(std::size_t pos=8;pos+4<=s.size()-4;pos+=4){auto p=word(s,pos);if(p){service=p;pmt=word(s,pos+2)&0x1fff;out.pat=true;break;}}if(pmt)break;
    }
    if(pmt)for(const auto& raw:sections(data,offset,pmt)){Bytes s(raw);if(s[0]!=2||s.size()<16||word(s,3)!=service||!(s[5]&1))continue;std::size_t offset=12+(word(s,10)&0xfff);if(offset>s.size()-4)continue;out.pmt=true;for(;offset+5<=s.size()-4;){auto type=s[offset];auto n=word(s,offset+3)&0xfff;offset+=5;if(offset+n>s.size()-4)break;codecs_for(type,s.subspan(offset,n),out);offset+=n;}break;}
    if(service)for(const auto& raw:sections(data,offset,0x11)){Bytes s(raw);if(s[0]!=0x42||s.size()<15)continue;for(std::size_t p=11;p+5<=s.size()-4;){auto sid=word(s,p),n=word(s,p+3)&0xfff;p+=5;if(p+n>s.size()-4)break;if(sid==service){auto d=s.subspan(p,n);for(std::size_t j=0;j+2<=d.size();){auto tag=d[j],size=d[j+1];j+=2;if(j+size>d.size())break;if(tag==0x48&&size>=3){auto provider=std::size_t(d[j+1]);if(provider+3<=size){auto len=std::size_t(d[j+2+provider]);if(len&&len+provider+3<=size){std::string name(reinterpret_cast<const char*>(d.data()+j+3+provider),len);if(std::all_of(name.begin(),name.end(),[](unsigned char x){return x>=32&&x<127;}))out.service=name;}}}j+=size;}}p+=n;}}
    return out;
}
std::string stream_sample_container(Bytes b){
    auto match=[&](std::size_t pos,std::string_view s){return pos+s.size()<=b.size()&&std::equal(s.begin(),s.end(),b.begin()+pos);};
    if(sync_offset(b)!=std::string::npos)return "MPEG-TS";
    if(b.size()>=8&&(match(4,"ftyp")||match(4,"styp")||match(4,"moof"))){auto size=(std::uint32_t(b[0])<<24)|(std::uint32_t(b[1])<<16)|(std::uint32_t(b[2])<<8)|b[3];if(size>=8||(size==1&&b.size()>=16))return "MP4/fMP4";}
    if(b.size()>=12&&match(0,"RIFF")&&match(8,"WAVE"))return "WAV";
    if(match(0,"FLV"))return "FLV";
    if(b.size()>=4&&b[0]==0x1a&&b[1]==0x45&&b[2]==0xdf&&b[3]==0xa3)return "Matroska/WebM";
    if(match(0,"ID3"))return "MPEG Audio";
    if(b.size()>=4&&b[0]==0xff&&(b[1]&0xe0)==0xe0&&(b[1]&0x18)!=8&&(b[1]&6)!=0&&(b[2]&0xf0)!=0&&(b[2]&0xf0)!=0xf0&&(b[2]&0x0c)!=0x0c)return "MPEG Audio";
    if(b.size()>=7&&b[0]==0xff&&(b[1]&0xf6)==0xf0){auto length=((b[3]&3u)<<11)|(unsigned(b[4])<<3)|(b[5]>>5);if(length>=7)return "AAC/ADTS";}
    return {};
}
std::string stream_probe_state_name(StreamProbeState s){
    switch(s){case StreamProbeState::sample:return "Медиаданные получены";case StreamProbeState::manifest:return "Манифест получен";case StreamProbeState::encrypted:return "Защищённый поток";case StreamProbeState::auth:return "Требуется авторизация";case StreamProbeState::denied:return "Сервер отказал";case StreamProbeState::unavailable:return "Нет ответа";case StreamProbeState::invalid:return "Поток не подтверждён";case StreamProbeState::cancelled:return "Отменено";}return {};
}
}
