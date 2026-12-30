#include "contour/rtsp_client_win.hpp"
#include "contour/h264_decoder_win.hpp"
#include "contour/camera_player_win.hpp"
#include <atomic>
#include <thread>
#include <windows.h>
#include <objbase.h>
#include <iostream>
#include <stdexcept>
#include <chrono>
using namespace contour;
using namespace std::chrono_literals;
void require(bool ok,const char* name){if(!ok)throw std::runtime_error(name);}
void audio_test(const rtsp::Uri& uri,const std::string& mode){
    std::stop_source owner;
    const auto law=mode=="audio-pcmu"?rtp::G711Law::pcmu:rtp::G711Law::pcma;
    if(mode=="audio-ownerless"){
        bool rejected=false;try{RtspSession r(uri,"fixture-user","fixture-pass",std::stop_token{},law);}
        catch(const std::invalid_argument&){rejected=true;}
        require(rejected,"explicit audio requires cancellable owner before socket");return;
    }
    const std::vector<std::int16_t> alaw={-32256,-30208,-19968,-12032,-8064,-4032,-2016,-1008,-264,-136,-40,-8,-8,8,8,8,40,136,264,1008,2016,4032,8064,12032,19968,30208,32256,12032,8,-12032,8,296};
    const std::vector<std::int16_t> mulaw={-32124,-30076,-19836,-11900,-7932,-4092,-1980,-988,-260,-132,-32,-8,-8,0,0,8,32,132,260,988,1980,4092,7932,11900,19836,30076,32124,11900,0,-11900,0,308};
    const auto& expected=law==rtp::G711Law::pcma?alaw:mulaw;
    const bool invalid=mode=="audio-session"||mode=="audio-missing-session"||mode=="audio-transport"||mode=="audio-foreign-transport"||
        mode=="audio-redirect"||mode=="audio-rechallenge"||mode=="audio-cseq"||mode=="audio-foreign"||mode=="audio-ambiguous"||
        mode=="audio-play-session"||mode=="audio-play-missing-session"||mode=="audio-play-rechallenge";
    if(invalid){
        bool failed=false;try{RtspSession r(uri,"fixture-user","fixture-pass",owner.get_token(),law);}
        catch(const std::exception&){failed=true;}
        require(failed,"rejected audio negotiation/PLAY response must not deliver or fall back");return;
    }
    std::unique_ptr<RtspSession> session;
    if(mode=="audio-default")session=std::make_unique<RtspSession>(uri,"fixture-user","fixture-pass",owner.get_token());
    else session=std::make_unique<RtspSession>(uri,"fixture-user","fixture-pass",owner.get_token(),law);
    const auto until=std::chrono::steady_clock::now()+10s;
    if(mode=="audio-overflow"||mode=="audio-reset"){
        bool failed=false;std::string detail;
        try{while(std::chrono::steady_clock::now()<until)(void)session->receive(owner.get_token(),200ms);}
        catch(const std::exception& e){failed=true;detail=e.what();}
        require(failed&&detail.find(mode=="audio-overflow"?"переполнена очередь аудио":"нарушена шкала времени аудио")!=std::string::npos,"audio queue/timeline exact failure");
        require(!session->take_audio(owner.get_token()),"audio failure revokes all pending PCM");return;
    }
    const auto from_hex=[](std::string_view s){rtp::Bytes b;for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s.substr(i,2)),nullptr,16)));return b;};
    const auto sps=from_hex("6742c00adc47b0110000030001000003000a8f122780"),pps=from_hex("68ce0fc8");
    const std::vector<rtp::Bytes> pictures={from_hex("6588843a118a000218f1c00040f63800087949c9c9d75d75d75d75e0"),from_hex("658882013a118a0002b7f1c00048e638000b6b49c9c9d75d75d75d75e0"),from_hex("65888404e84628000d5fc700016d68e00021f32727275d75d75d75d780"),from_hex("658882013a118a000357f1c0005b5a3800087cc9c9c9d75d75d75d75e0")};
    if(mode!="audio-default"){
        std::stop_source other;bool denied=false;try{(void)session->receive(other.get_token(),1ms);}catch(const std::invalid_argument&){denied=true;}
        require(denied,"wrong owner cannot pump audio session");
    }
    unsigned video=0,audio=0;
    std::vector<rtp::G711Block> blocks;
    while(video<(mode=="audio-stop"?1u:4u)){
        require(std::chrono::steady_clock::now()<until,"owned two-track time limit");
        auto v=session->receive(owner.get_token(),200ms);
        if(v){rtp::Bytes expected_video;for(const auto& n:{sps,pps,pictures.at(video)}){expected_video.insert(expected_video.end(),{0,0,0,1});expected_video.insert(expected_video.end(),n.begin(),n.end());}if(!v->idr||v->timestamp!=90000+video*18000||v->annexb!=expected_video){
            std::size_t mismatch=0;
            while(mismatch<v->annexb.size()&&mismatch<expected_video.size()&&v->annexb[mismatch]==expected_video[mismatch])++mismatch;
            std::cerr<<"Owned H264 AU index="<<video<<" idr="<<v->idr<<" ts="<<v->timestamp<<" expected_ts="<<(90000+video*18000)<<" bytes="<<v->annexb.size()<<" expected_bytes="<<expected_video.size()<<" first_mismatch="<<mismatch<<"\n";
            require(false,"exact existing H264 picture");
        }++video;}
        if(mode=="audio-stop"&&video==1){
            std::stop_source foreign;bool rejected=false;
            try{(void)session->take_audio(foreign.get_token());}catch(const std::invalid_argument&){rejected=true;}
            require(rejected,"foreign owner cannot take pending PCM");
            auto first=session->take_audio(owner.get_token());
            require(first&&first->pcm==expected&&first->sequence==65535&&first->timestamp==0xfffffff0&&first->ssrc==22,"actual pending first PCM before stop");
            owner.request_stop();
            require(!session->take_audio(owner.get_token()),"cancelled exact owner cannot take second queued block");
            bool stopped=false;try{(void)session->receive(owner.get_token(),200ms);}catch(const std::exception&){stopped=true;}
            require(stopped&&!session->take_audio(owner.get_token()),"no late audio publication after stop/teardown");
            std::cout<<"PASS exact audio owner rejected, actual first PCM, queued second revoked after owner cancellation\n";return;
        }
        if(mode=="audio-stop")continue; // preserve queued PCM until first actual video receipt
        std::stop_source foreign;if(mode!="audio-default"){
            bool rejected=false;try{(void)session->take_audio(foreign.get_token());}catch(const std::invalid_argument&){rejected=true;}
            require(rejected,"foreign audio owner cannot consume");
        }
        while(auto b=session->take_audio(owner.get_token())){blocks.push_back(std::move(*b));++audio;}
    }
    require(session->lost()==0,"optional audio did not alter video sequence");
    if(mode=="audio-default")require(audio==0,"legacy default ignores audio media even when advertised/received");
    else{
        require(audio==4&&blocks.size()==4,"actual four memory-only PCM blocks");
        for(unsigned i=0;i<4;++i){
            const auto& b=blocks[i];const bool gap=mode=="audio-gap"&&i==1;
            const std::uint32_t ts=0xfffffff0u+static_cast<std::uint32_t>(expected.size())*i+(mode=="audio-gap"&&i?64u:0u);
            auto seq=static_cast<std::uint16_t>(65535u+i+(mode=="audio-gap"&&i?1u:0u));
            require(b.pcm==expected&&b.sequence==seq&&b.timestamp==ts&&b.ssrc==22&&b.marker==(i==0)&&b.first==(i==0)&&
                b.missing_packets==(gap?1u:0u)&&b.unobserved_samples==(gap?64u:0u)&&b.discontinuous()==gap,"exact independent PCM/timestamp/sequence/gap, no synthesized samples");
        }
    }
    session->close();require(!session->take_audio(owner.get_token()),"close revokes audio");
    std::cout<<"PASS actual interleaved independent H264 units="<<video<<" G.711 PCM blocks="<<audio<<" mode="<<mode<<"\n";
}
int main(int argc,char** argv){
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 2;struct Com{~Com(){CoUninitialize();}} com;
    try{
        if(argc!=3)return 2;auto uri=rtsp::parse_uri(argv[1]);std::string mode=argv[2];std::unique_ptr<H264Decoder> decode;
        if(mode.starts_with("audio-")){audio_test(uri,mode);return 0;}
        if(mode=="player"){
            NativeCameraPlayer player;std::atomic<bool> red=false,blue=false;std::atomic<unsigned> observed=0;
            player.start(uri,"fixture-user","fixture-pass",[&]{auto s=player.state();if(auto f=s.frame){if(f->width==64&&f->height==48&&f->bgra.size()==64*48*4){auto i=(std::size_t(f->height/2)*f->width+f->width/2)*4;if(f->bgra[i+2]>180&&f->bgra[i]<85)red=true;if(f->bgra[i]>180&&f->bgra[i+2]<85)blue=true;observed=s.decoded;}}});
            auto until=std::chrono::steady_clock::now()+25s;while(std::chrono::steady_clock::now()<until){auto s=player.state();if(s.phase==CameraPlayPhase::failed){player.stop();if(s.unavailable){std::cout<<"SKIP independently missing native H264 decoder: "<<s.note<<"\n";return 77;}throw std::runtime_error(s.note);}if(red&&blue&&observed>=4)break;std::this_thread::sleep_for(20ms);}
            require(red&&blue&&observed>=4,"live player did not publish independent red and blue pixels");std::this_thread::sleep_for(300ms);player.stop();auto stopped=player.state();require(stopped.phase==CameraPlayPhase::off&&!stopped.frame,"stop must clear frame");std::cout<<"PASS native camera worker live pixels and cleared stop\n";return 0;
        }
        if(mode=="decode"){try{decode=std::make_unique<H264Decoder>();}catch(const DecoderUnavailable& e){std::cout<<"SKIP independently missing native H264 decoder: "<<e.what()<<"\n";return 77;}}
        std::stop_source stop;
        if(mode=="reject"||mode=="wrong"){
            bool rejected=false;try{RtspSession r(uri,"fixture-user",mode=="wrong"?"wrong":"fixture-pass",stop.get_token());}catch(const std::exception&){rejected=true;}require(rejected,"unsafe RTSP or wrong digest accepted");return 0;
        }
        RtspSession session(uri,"fixture-user","fixture-pass",stop.get_token());
        auto deadline=std::chrono::steady_clock::now()+12s;unsigned units=0;bool red=false,blue=false;
        auto observe=[&](const std::optional<CameraFrame>& f){
            if(!f)return;
            require(f->width==64&&f->height==48&&f->bgra.size()==64*48*4,"native decoded dimensions");
            auto i=(std::size_t(f->height/2)*f->width+f->width/2)*4;
            if(f->bgra[i+2]>180&&f->bgra[i]<85)red=true;if(f->bgra[i]>180&&f->bgra[i+2]<85)blue=true;
        };
        while(units<4){
            require(std::chrono::steady_clock::now()<deadline,"RTSP receive timeout");
            auto u=session.receive(stop.get_token(),200ms);if(!u)continue;
            require(u->idr&&u->timestamp==90000+units*18000&&u->annexb.size()>50,"exact RTP access unit");
            ++units;if(decode)observe(decode->push(*u));
        }
        require(session.lost()==0,"unexpected RTP loss");session.close();
        if(decode){observe(decode->drain());require(decode->decoded()>=2&&red&&blue,"independent red and blue pixel evidence");std::cout<<"PASS native Media Foundation H264 red+blue decoded pixels ("<<decode->decoded()<<" frames)\n";}
        else std::cout<<"PASS actual RTSP TCP four reassembled H264 access units, Digest, SETUP/PLAY/TEARDOWN\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"RTSP native failure: "<<e.what()<<"\n";return 1;}
}
