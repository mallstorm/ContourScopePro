#include "contour/rtsp_client_win.hpp"
#include "contour/raw_stream_win.hpp"
#include "contour/onvif_auth.hpp"
#include "contour/onvif_crypto_win.hpp"
#include <windows.h>
#include <array>
#include <deque>
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace contour {
namespace{
using Clock=std::chrono::steady_clock;
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());}
struct Secret{std::string& s;~Secret(){wipe(s);}};
bool safe(std::string_view s){return s.size()<=8192&&std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c>=127;});}
std::string lower(std::string_view s){std::string x(s);for(auto& c:x)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return x;}
std::string_view trim(std::string_view x){while(!x.empty()&&x.front()==' ')x.remove_prefix(1);while(!x.empty()&&x.back()==' ')x.remove_suffix(1);return x;}
std::span<const std::uint8_t> bytes(std::string_view s){return{reinterpret_cast<const std::uint8_t*>(s.data()),s.size()};}
void ensure(std::stop_token stop){if(stop.stop_requested())throw std::runtime_error("RTSP: отменено");}
std::optional<std::uint32_t> announced_ssrc(std::string_view value){
    // Caller already proved the exact audio transport grammar and unique SSRC.
    auto x=lower(value);std::string_view rest=x;
    while(!rest.empty()){
        auto n=rest.find(';');auto field=trim(rest.substr(0,n));
        if(field.starts_with("ssrc=")){auto a=field.substr(5);std::uint32_t id=0;auto [end,ec]=std::from_chars(a.data(),a.data()+a.size(),id,16);
            if(a.size()!=8||ec!=std::errc{}||end!=a.data()+a.size())throw std::runtime_error("RTSP: неверный SSRC аудио");return id;}
        if(n==std::string_view::npos)break;rest.remove_prefix(n+1);
    }return {};
}
void wipe_pcm(rtp::G711Block& b)noexcept{if(!b.pcm.empty())SecureZeroMemory(b.pcm.data(),b.pcm.size()*sizeof(std::int16_t));}
std::chrono::seconds keepalive(std::string_view session){
    unsigned timeout=60;auto sem=session.find(';');if(sem!=std::string_view::npos){session.remove_prefix(sem+1);while(!session.empty()){
        auto n=session.find(';');auto part=trim(session.substr(0,n));if(part.starts_with("timeout=")){auto v=part.substr(8);unsigned x=0;auto [end,ec]=std::from_chars(v.data(),v.data()+v.size(),x);if(ec!=std::errc{}||end!=v.data()+v.size()||x<5||x>86400)throw std::runtime_error("RTSP: неверный timeout");timeout=x;}
        if(n==std::string_view::npos)break;session.remove_prefix(n+1);}}
    return std::chrono::seconds(std::clamp(timeout/2,2u,30u));
}
}
struct RtspSession::Impl{
    rtsp::Uri uri,aggregate;std::unique_ptr<RawStream> stream;rtsp::Reader reader;std::unique_ptr<rtp::H264> h264;
    std::string user,password,session,cnonce;std::optional<DigestChallenge> digest;
    unsigned cseq=0,nc=0,payload_type=0;std::optional<std::uint32_t> rtp_ssrc;bool playing=false,closed=false;
    std::chrono::seconds interval{25};Clock::time_point next_keepalive{},last_rtp{},started{};
    std::deque<rtp::AccessUnit> ready;std::size_t queued=0;
    const std::optional<rtp::G711Law> requested_audio;
    const std::stop_token audio_owner;
    std::unique_ptr<rtp::G711> g711;std::optional<std::uint32_t> audio_ssrc;
    std::deque<rtp::G711Block> audio_ready;std::size_t audio_queued=0;
    unsigned audio_payload_type=0;
    static constexpr std::size_t max_audio_blocks=8,max_audio_samples=max_audio_blocks*rtp::g711_max_samples;
    void revoke_audio()noexcept{
        for(auto& b:audio_ready)wipe_pcm(b);
        audio_ready.clear();audio_queued=0;g711.reset();audio_ssrc.reset();
    }
    void exact_audio_owner(std::stop_token stop)const{
        if(requested_audio&&stop!=audio_owner)throw std::invalid_argument("RTSP: другой владелец аудиосеанса");
    }
    Impl(rtsp::Uri u,std::string name,std::string secret,std::optional<rtp::G711Law> audio={},std::stop_token owner={}):uri(std::move(u)),aggregate(uri),user(std::move(name)),password(std::move(secret)),requested_audio(audio),audio_owner(owner){}
    ~Impl(){revoke_audio();wipe(user);wipe(password);wipe(cnonce);}
    void accept_frame(const rtsp::Interleaved& f){
        if(!playing||!h264)return;
        if(requested_audio&&audio_owner.stop_requested()){revoke_audio();ensure(audio_owner);}
        if(f.channel==2&&g711){
            auto p=rtp::parse(f.payload);
            if(!p||p->type!=audio_payload_type||(audio_ssrc&&*audio_ssrc!=p->ssrc))return;
            auto block=g711->feed(f.payload);
            if(g711->needs_reset()){revoke_audio();throw std::runtime_error("RTSP: нарушена шкала времени аудио; завершён сеанс");}
            if(!block)return;
            if(audio_owner.stop_requested()){wipe_pcm(*block);revoke_audio();ensure(audio_owner);}
            if(audio_ready.size()>=max_audio_blocks||block->pcm.size()>max_audio_samples-audio_queued){
                wipe_pcm(*block);revoke_audio();throw std::runtime_error("RTSP: переполнена очередь аудио; завершён сеанс");
            }
            // If allocation fails, the block must still be wiped, and the optional session closes.
            try{audio_ready.push_back(std::move(*block));}catch(...){wipe_pcm(*block);throw;}
            audio_queued+=audio_ready.back().pcm.size();return;
        }
        if(f.channel!=0)return;
        auto p=rtp::parse(f.payload);if(!p||p->type!=payload_type)return;
        if(!rtp_ssrc)rtp_ssrc=p->ssrc;else if(*rtp_ssrc!=p->ssrc)return;
        last_rtp=Clock::now();auto before=h264->lost();auto unit=h264->feed(f.payload);if(h264->lost()!=before){ready.clear();queued=0;}if(!unit)return;
        if(ready.size()>=8||unit->annexb.size()>8*1024*1024-queued){ready.clear();queued=0;h264->discontinuity();return;}
        queued+=unit->annexb.size();ready.push_back(std::move(*unit));
    }
    std::optional<rtsp::Frame> next_frame(std::stop_token stop,Clock::time_point deadline){
        std::array<std::uint8_t,16384> b{};while(true){
            ensure(stop);if(auto f=reader.next())return f;
            auto left=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now());if(left.count()<=0)return {};
            auto n=stream->receive(b,stop,std::min(left,std::chrono::milliseconds(200)));if(n)reader.feed(std::span(b.data(),n));
        }
    }
    std::string authorization(std::string_view method,const rtsp::Uri& target){
        if(!digest||user.empty())return {};
        if(nc>=1000000)throw std::runtime_error("RTSP: истёк предел запросов");
        return camera_digest_header(*digest,method,target.string(),user,password,cnonce,camera_cng_hash,++nc);
    }
    std::string build_request(std::string_view method,const rtsp::Uri& target,std::string_view extra,bool auth=true){
        if(target.host!=uri.host||target.port!=uri.port||!safe(target.string())||++cseq>1000000)throw std::runtime_error("RTSP: неверный адрес или предел CSeq");
        std::string message=std::string(method)+" "+target.string()+" RTSP/1.0\r\nCSeq: "+std::to_string(cseq)+"\r\nUser-Agent: ContourScopePro/1\r\n";
        if(!extra.empty())message+=extra;
        if(!session.empty())message+="Session: "+session+"\r\n";
        if(auth){auto value=authorization(method,target);Secret clean{value};if(!value.empty())message+="Authorization: "+value+"\r\n";}
        message+="\r\n";return message;
    }
    rtsp::Response request(std::string_view method,const rtsp::Uri& target,std::string_view extra,std::stop_token stop,bool allow_challenge=true){
        for(unsigned retry=0;retry<2;++retry){
            auto message=build_request(method,target,extra);Secret clean{message};auto expected=cseq;stream->send(bytes(message),stop);
            auto deadline=Clock::now()+std::chrono::seconds(8);
            for(;;){
                if(Clock::now()>=deadline)throw std::runtime_error("RTSP: сервер не ответил вовремя");auto f=next_frame(stop,deadline);if(!f)throw std::runtime_error("RTSP: сервер не ответил");
                if(auto m=std::get_if<rtsp::Interleaved>(&*f)){accept_frame(*m);continue;}
                auto r=std::get<rtsp::Response>(std::move(*f));if(r.cseq!=expected)throw std::runtime_error("RTSP: чужой CSeq");
                if(r.status==401){
                    if(!allow_challenge||retry||user.empty()||!r.headers.contains("www-authenticate"))throw std::runtime_error("RTSP: сервер отклонил авторизацию");
                    try{digest=parse_camera_digest(r.headers.at("www-authenticate"));wipe(cnonce);cnonce=camera_hex(camera_nonce());nc=0;}catch(...){throw std::runtime_error("RTSP: неподдерживаемая Digest-авторизация");}
                    break;
                }
                if(r.status>=300&&r.status<400)throw std::runtime_error("RTSP: перенаправление не разрешено");
                if(r.status<200||r.status>=300)throw std::runtime_error("RTSP: статус "+std::to_string(r.status));
                if(!session.empty()&&r.headers.contains("session")&&rtsp::session_id(r.headers.at("session"))!=session)throw std::runtime_error("RTSP: изменился Session");
                return r;
            }
        }throw std::runtime_error("RTSP: авторизация не подтверждена");
    }
    void connect(std::stop_token stop){
        if(requested_audio&&(!audio_owner.stop_possible()||audio_owner!=stop))throw std::invalid_argument("RTSP: аудио требует точного отменяемого владельца");
        if(user.size()>256||password.size()>4096||(user.empty()&&!password.empty()))throw std::invalid_argument("RTSP: неверные данные входа");
        auto checked=rtsp::parse_uri(uri.string());if(checked.host!=uri.host||checked.port!=uri.port||checked.target!=uri.target)throw std::invalid_argument("RTSP: неверный адрес");
        stream=std::make_unique<RawStream>(uri.host,uri.port,false,stop);
        (void)request("OPTIONS",uri,{},stop);
        auto description=request("DESCRIBE",uri,"Accept: application/sdp\r\n",stop);
        if(!description.headers.contains("content-type"))throw std::runtime_error("RTSP: SDP не объявлен");
        auto type=lower(description.headers.at("content-type"));if(trim(std::string_view(type).substr(0,type.find(';')))!="application/sdp")throw std::runtime_error("RTSP: неверный тип SDP");
        auto base=uri;
        if(description.headers.contains("content-base"))base=rtsp::resolve(uri,description.headers.at("content-base"));
        else if(description.headers.contains("content-location"))base=rtsp::resolve(uri,description.headers.at("content-location"));
        auto track=rtsp::parse_sdp(base,description.body);aggregate=track.aggregate;payload_type=track.payload_type;h264=std::make_unique<rtp::H264>(static_cast<std::uint8_t>(track.payload_type));
        if(!track.sps.empty()&&!track.pps.empty())h264->parameter_sets(track.sps,track.pps);
        // Explicit audio selection is fully validated before either SETUP. No
        // default audio choice and no request to a foreign/ambiguous track.
        std::optional<rtsp::AudioTrack> audio;
        if(requested_audio)audio.emplace(rtsp::parse_g711_sdp(base,description.body,*requested_audio,rtsp::VideoCodec::h264));
        auto setup=request("SETUP",track.control,"Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n",stop);
        if(!setup.headers.contains("transport")||!rtsp::transport_tcp(setup.headers.at("transport"))||!setup.headers.contains("session"))throw std::runtime_error("RTSP: сервер не подтвердил TCP interleaved");
        session=rtsp::session_id(setup.headers.at("session"));interval=keepalive(setup.headers.at("session"));
        if(audio){
            auto sound=request("SETUP",audio->control,"Transport: RTP/AVP/TCP;unicast;interleaved=2-3\r\n",stop,false);
            // Explicit second SETUP cannot renegotiate digest, change Session,
            // redirect, select different transport, or silently fall back.
            if(!sound.headers.contains("session")||rtsp::session_id(sound.headers.at("session"))!=session||
                !sound.headers.contains("transport")||!rtsp::transport_tcp(sound.headers.at("transport"),rtsp::TrackChannels::audio))
                throw std::runtime_error("RTSP: аудиосеанс/TCP interleaved не подтверждён");
            audio_ssrc=announced_ssrc(sound.headers.at("transport"));
            audio_payload_type=audio->payload_type;
            g711=std::make_unique<rtp::G711>(audio->law,audio->payload_type);
            auto play=request("PLAY",aggregate,{},stop,false);
            if(!play.headers.contains("session")||rtsp::session_id(play.headers.at("session"))!=session)
                throw std::runtime_error("RTSP: PLAY аудиосеанса не подтверждён");
        }else (void)request("PLAY",aggregate,{},stop);
        playing=true;started=last_rtp=Clock::now();next_keepalive=started+interval;
    }
    std::optional<rtp::AccessUnit> receive(std::stop_token stop,std::chrono::milliseconds timeout){
        ensure(stop);if(!playing||closed)throw std::runtime_error("RTSP: сеанс не запущен");
        auto deadline=Clock::now()+std::clamp(timeout,std::chrono::milliseconds(1),std::chrono::milliseconds(1000));
        for(;;){
            ensure(stop);if(!ready.empty()){auto au=std::move(ready.front());ready.pop_front();queued-=au.annexb.size();return au;}
            auto now=Clock::now();if(now>=deadline)return {};
            if(now-started>std::chrono::minutes(30))throw std::runtime_error("RTSP: завершён предел сеанса 30 минут, можно подключиться снова");
            if(now-last_rtp>std::chrono::seconds(15))throw std::runtime_error("RTSP: видеопакеты не поступают");
            if(now>=next_keepalive){(void)request("OPTIONS",aggregate,{},stop,!requested_audio);next_keepalive=Clock::now()+interval;continue;}
            auto f=next_frame(stop,std::min(deadline,next_keepalive));if(!f){if(Clock::now()>=deadline)return {};continue;}
            if(auto packet=std::get_if<rtsp::Interleaved>(&*f))accept_frame(*packet);
            else throw std::runtime_error("RTSP: неожиданный ответ вне запроса");
        }
    }
    std::optional<rtp::G711Block> take_audio(std::stop_token stop){
        if(!requested_audio)return {};
        exact_audio_owner(stop);
        if(stop.stop_requested()){close();return {};}
        if(closed||!playing||audio_ready.empty())return {};
        auto out=std::move(audio_ready.front());audio_ready.pop_front();audio_queued-=out.pcm.size();
        if(stop.stop_requested()){wipe_pcm(out);close();return {};}
        return std::optional<rtp::G711Block>{std::move(out)};
    }
    void close()noexcept{
        if(closed)return;closed=true;playing=false;revoke_audio();
        try{if(stream&&!session.empty()){auto message=build_request("TEARDOWN",aggregate,{});Secret clean{message};stream->send(bytes(message),{},std::chrono::milliseconds(300));}}catch(...){}
        stream.reset();ready.clear();queued=0;
    }
};
RtspSession::RtspSession(const rtsp::Uri& uri,std::string user,std::string password,std::stop_token stop):impl_(std::make_unique<Impl>(uri,std::move(user),std::move(password))){try{impl_->connect(stop);}catch(...){impl_->close();throw;}}
RtspSession::RtspSession(const rtsp::Uri& uri,std::string user,std::string password,std::stop_token stop,rtp::G711Law audio):
    impl_(std::make_unique<Impl>(uri,std::move(user),std::move(password),audio,stop)){try{impl_->connect(stop);}catch(...){impl_->close();throw;}}
RtspSession::~RtspSession(){close();}
std::optional<rtp::AccessUnit> RtspSession::receive(std::stop_token stop,std::chrono::milliseconds timeout){
    impl_->exact_audio_owner(stop);
    if(!impl_->requested_audio)return impl_->receive(stop,timeout);
    try{return impl_->receive(stop,timeout);}catch(...){impl_->close();throw;}
}
std::optional<rtp::G711Block> RtspSession::take_audio(std::stop_token stop){return impl_->take_audio(stop);}
unsigned RtspSession::lost()const{return impl_->h264?impl_->h264->lost():0;}
void RtspSession::close()noexcept{if(impl_)impl_->close();}
}
