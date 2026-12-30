#include "contour/rtsp_client_win.hpp"
#include "contour/h264_decoder_win.hpp"
#include "contour/camera_player_win.hpp"
#include "contour/pcm_playout.hpp"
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

struct TestMemorySink final:PcmMemorySink{
    std::vector<std::int16_t> accepted;
    std::size_t available=0,limit=1600,write_calls=0,resets=0;
    bool invalid=false,fail_reset=false,throw_write=false;
    std::stop_source* cancel_capacity=nullptr,*cancel_write=nullptr;
    std::size_t capacity()override{if(cancel_capacity)cancel_capacity->request_stop();return available;}
    std::size_t write(std::span<const std::int16_t> data)override{
        ++write_calls;if(throw_write)throw std::runtime_error("owned sink failure");
        if(invalid)return data.size()+1;
        auto n=std::min(limit,data.size());accepted.insert(accepted.end(),data.begin(),data.begin()+n);
        if(cancel_write)cancel_write->request_stop();return n;
    }
    bool reset()override{++resets;std::fill(accepted.begin(),accepted.end(),0);accepted.clear();return !fail_reset;}
};
void playout_unit(){
    using S=PcmPlayout::State;using B=rtp::G711Block;
    auto now=PcmPlayout::Clock::now();
    auto block=[](std::size_t n,std::uint16_t seq=10,std::uint32_t ts=10,bool first=true){return B{std::vector<std::int16_t>(n,37),ts,22,seq,false,first,0,0};};
    bool rejected=false;TestMemorySink unused;try{PcmPlayout p({},1,unused);}catch(const std::invalid_argument&){rejected=true;}
    require(rejected&&unused.resets==0&&unused.write_calls==0,"no owner no sink access");
    for(int test=0;test<10;++test){
        std::stop_source owner;auto token=owner.get_token();TestMemorySink sink;PcmPlayout p(token,8,sink);
        auto first=block(test==0?1600:4);require(p.enqueue(std::move(first),token,8,now)&&first.pcm.empty(),"actual source consumed and bounded accepted");
        if(test==0){require(p.pending(token,8)==1600&&p.pump(token,8)==0&&sink.write_calls==0,"exact full 200ms capacity; no writes to full sink");auto over=block(1,11,1610,false);require(!p.enqueue(std::move(over),token,8,now),"overflow fails closed");}
        if(test==1){auto duplicate=block(4);require(!p.enqueue(std::move(duplicate),token,8,now),"duplicate fails closed");}
        if(test==2){sink.available=1601;require(!p.pump(token,8),"invalid capacity receipt");}
        if(test==3){sink.available=4;sink.invalid=true;require(!p.pump(token,8),"invalid write receipt");}
        if(test==4){sink.available=4;sink.throw_write=true;require(!p.pump(token,8),"sink failure");}
        if(test==5){require(!p.pump(token,9)&&sink.write_calls==0,"stale generation cannot write");}
        if(test==6){sink.available=4;sink.cancel_capacity=&owner;require(!p.pump(token,8)&&sink.write_calls==0,"cancel during capacity before write");}
        if(test==7){sink.available=4;sink.cancel_write=&owner;require(!p.pump(token,8)&&sink.write_calls==1,"cancel during accepted write no success receipt");}
        if(test==8){auto early=block(1,11,14,false);require(!p.enqueue(std::move(early),token,8,now-1ms),"backwards observed monotonic anchor refused");}
        if(test==9){sink.fail_reset=true;auto gap=block(1,12,16,false);gap.missing_packets=1;gap.unobserved_samples=2;require(!p.enqueue(std::move(gap),token,8,now),"failed sink gap reset");}
        auto state=p.state(token,8);require(state==(test==6||test==7?S::stopped:S::failed)&&!p.pending(token,8)&&!p.anchor(token,8)&&sink.accepted.empty(),"terminal no publication or pending memory");
        sink.available=4;auto late=block(1,11,14,false);require(!p.enqueue(std::move(late),token,8,now)&&late.pcm.empty()&&!p.pump(token,8),"terminal sticky and late source wiped");
    }
    std::stop_source owner,foreign;TestMemorySink sink;PcmPlayout p(owner.get_token(),1,sink);auto first=block(4);
    require(p.enqueue(std::move(first),owner.get_token(),1,now),"exact owner initial");
    rejected=false;try{(void)p.pump(foreign.get_token(),1);}catch(const std::invalid_argument&){rejected=true;}
    require(rejected&&sink.write_calls==0&&p.pending(owner.get_token(),1)==4,"foreign cannot touch owner's queue");
    sink.available=4;sink.limit=0;require(p.pump(owner.get_token(),1)==0&&p.pending(owner.get_token(),1)==4,"zero receipt retains exact suffix");
    owner.request_stop();require(p.pending(owner.get_token(),1)==0&&p.state(owner.get_token(),1)==S::stopped,"late cancellation observed before access");
    std::cout<<"PASS bounded PCM controller 1600 max; overflow/duplicate/invalid capacity/write/failure/stale/cancel before+after write/gap reset/foreign/zero/monotonic\n";
}
void actual_playout(std::vector<rtp::G711Block>& blocks,const std::vector<std::int16_t>& expected,std::stop_token token,bool gap){
    TestMemorySink sink;PcmPlayout p(token,77,sink);auto now=PcmPlayout::Clock::now();
    std::vector<std::int16_t> target;
    for(std::size_t i=0;i<blocks.size();++i){
        auto ts=blocks[i].timestamp;require(p.enqueue(std::move(blocks[i]),token,77,now+i*1ms)&&blocks[i].pcm.empty(),"actual owned PCM passed to controller, no extra copy");
        if(i==0||(gap&&i==1)){target.clear();require(p.anchor(token,77)&&p.anchor(token,77)->rtp_timestamp==ts&&p.anchor(token,77)->observed==now+i*1ms,"exact first/gap monotonic anchor");}
        if(gap&&i==1)require(p.pending(token,77)==expected.size()&&sink.accepted.empty()&&sink.resets==2,"gap flushed old pending and accepted memory");
        require(p.pump(token,77)==0&&p.pending(token,77)==expected.size(),"full sink retains actual pending packet");
        sink.available=expected.size();sink.limit=7;require(p.pump(token,77)==7&&p.pending(token,77)==expected.size()-7,"exact partial accepted prefix");
        if(gap&&i==0){sink.available=0;continue;} // independently measured gap will discard the suffix
        sink.limit=1600;require(p.pump(token,77)==expected.size()-7&&!p.pending(token,77),"exact partial suffix");
        target.insert(target.end(),expected.begin(),expected.end());require(sink.accepted==target,"actual independently encoded PCM exact memory sink no fabricated samples");
        sink.available=0;
    }
    require(sink.accepted==target&&sink.resets==(gap?2u:1u),"actual PCM exact complete final anchor epoch");
    p.stop(token,77);require(!p.pending(token,77)&&sink.accepted.empty()&&p.state(token,77)==PcmPlayout::State::stopped,"explicit revoke actual memory sink");
    std::cout<<"PASS actual RTSP PCM to bounded memory playout gap="<<gap<<" partial/zero capacity exact independent samples, no device\n";
}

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
    if(mode=="audio-pcma"||mode=="audio-pcmu"||mode=="audio-gap")actual_playout(blocks,expected,owner.get_token(),mode=="audio-gap");
    session->close();require(!session->take_audio(owner.get_token()),"close revokes audio");
    std::cout<<"PASS actual interleaved independent H264 units="<<video<<" G.711 PCM blocks="<<audio<<" mode="<<mode<<"\n";
}
int main(int argc,char** argv){
    if(argc==2&&std::string_view(argv[1])=="playout-unit"){try{playout_unit();return 0;}catch(const std::exception& e){std::cerr<<"PCM failure: "<<e.what()<<"\n";return 1;}}
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 2;struct Com{~Com(){CoUninitialize();}} com;
    try{
        if(argc!=3)return 2;auto uri=rtsp::parse_uri(argv[1]);std::string mode=argv[2];std::unique_ptr<H264Decoder> decode;
        if(mode.starts_with("audio-")){audio_test(uri,mode);return 0;}
        if(mode=="player"||mode=="player-lifecycle"){
            NativeCameraPlayer player;
            auto unavailable=[&](const CameraPlayState& s){if(s.phase!=CameraPlayPhase::failed)return false;if(s.unavailable){std::cout<<"SKIP independently missing native H264 decoder: "<<s.note<<"\n";return true;}throw std::runtime_error(s.note);};
            auto pixels=[](const CameraPlayState& s){int color=0;if(auto f=s.frame){if(f->width==64&&f->height==48&&f->bgra.size()==64*48*4){auto i=(std::size_t(f->height/2)*f->width+f->width/2)*4;if(f->bgra[i+2]>180&&f->bgra[i]<85)color=1;if(f->bgra[i]>180&&f->bgra[i+2]<85)color=2;}}return color;};
            player.request_stop();require(player.poll_cleanup()&&player.state().phase==CameraPlayPhase::off&&!player.state().frame,"idle revoke no worker");
            player.start(uri,"fixture-user","fixture-pass");
            if(mode=="player"){
                bool red=false,blue=false;unsigned observed=0;
                auto until=std::chrono::steady_clock::now()+25s;while(std::chrono::steady_clock::now()<until){
                    auto s=player.state();if(unavailable(s)){player.stop();return 77;}
                    const auto color=pixels(s);red|=color==1;blue|=color==2;if(color)observed=s.decoded;
                    if(red&&blue&&observed>=4)break;std::this_thread::sleep_for(2ms);
                }
                require(red&&blue&&observed>=4,"live player did not publish independent red and blue pixels");
                std::this_thread::sleep_for(300ms);player.stop();auto stopped=player.state();
                require(stopped.phase==CameraPlayPhase::off&&!stopped.frame&&!stopped.cleanup_pending,"stop must clear frame");
                std::cout<<"PASS native camera worker live pixels and cleared stop\n";return 0;
            }
            auto wait_pixels=[&](std::uint64_t generation,bool allow_skip){
                auto limit=std::chrono::steady_clock::now()+20s;while(std::chrono::steady_clock::now()<limit){
                    auto s=player.state();if(unavailable(s)){if(allow_skip)return false;throw std::runtime_error("second actual decoder unavailable");}
                    require(s.generation==generation,"stale generation cannot overwrite current");
                    if(pixels(s)&&s.phase==CameraPlayPhase::playing)return true;std::this_thread::sleep_for(2ms);
                }throw std::runtime_error("actual lifecycle video pixels timeout");
            };
            auto first=player.state().generation;require(first!=0,"first generation");
            if(!wait_pixels(first,true)){player.stop();return 77;}
            bool refused=false;try{player.start(uri,"fixture-user","fixture-pass");}catch(const std::runtime_error&){refused=true;}
            require(refused&&player.state().generation==first,"active exact worker prevents overlapping launch");
            auto revoke_and_reap=[&](std::uint64_t generation){
                auto started=std::chrono::steady_clock::now();player.request_stop();
                auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
                auto off=player.state();require(off.phase==CameraPlayPhase::off&&!off.frame&&off.generation==generation&&off.cleanup_pending,"immediate frame access revoked, cleanup pending");
                require(elapsed<500,"UI stop request unexpectedly blocked");
                auto limit=std::chrono::steady_clock::now()+10s;
                while(!player.poll_cleanup()){
                    auto s=player.state();require(s.phase==CameraPlayPhase::off&&!s.frame&&s.generation==generation,"no late old frame while draining");
                    require(std::chrono::steady_clock::now()<limit,"owned worker shutdown timeout");std::this_thread::sleep_for(2ms);
                }
                auto s=player.state();require(s.phase==CameraPlayPhase::off&&!s.frame&&!s.cleanup_pending&&s.generation==generation,"native handle signalled and reaped");
                std::cout<<"PASS camera generation="<<generation<<" request_stop_ms="<<elapsed<<" actual worker signalled/reaped no late frame\n";
            };
            revoke_and_reap(first);
            player.start(uri,"fixture-user","fixture-pass");const auto second=player.state().generation;
            require(second>first&&wait_pixels(second,false),"explicit fresh generation only after cleanup");
            revoke_and_reap(second);
            std::cout<<"PASS actual native camera lifecycle active overlap denied, two explicit generations with real pixels and nonblocking revoke\n";return 0;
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
