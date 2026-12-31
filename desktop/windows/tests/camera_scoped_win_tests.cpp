#include "contour/camera_player_win.hpp"
#include "contour/raw_stream_win.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
int color(const CameraPlayState& s){
    if(!s.frame)return 0;auto& frame=*s.frame;
    require(frame.width==64&&frame.height==48&&frame.bgra.size()==64*48*4,"actual decoded dimensions");
    auto i=(std::size_t(frame.height/2)*frame.width+frame.width/2)*4;
    if(frame.bgra[i+2]>180&&frame.bgra[i]<85)return 1;
    if(frame.bgra[i]>180&&frame.bgra[i+2]<85)return 2;
    return 0;
}
void touch(const std::filesystem::path& p){std::ofstream f(p,std::ios::binary);if(!f)throw std::runtime_error("owned marker");f<<"1";}
void wait_file(const std::filesystem::path& p){auto end=std::chrono::steady_clock::now()+8s;while(!std::filesystem::exists(p)){require(std::chrono::steady_clock::now()<end,"owned marker timeout");std::this_thread::sleep_for(5ms);}}
void reap(NativeCameraPlayer& player,std::uint64_t generation){
    auto end=std::chrono::steady_clock::now()+10s;
    while(!player.poll_cleanup()){auto s=player.state();require(!s.frame&&s.generation==generation,"late revoked frame");require(std::chrono::steady_clock::now()<end,"exact native thread did not exit");std::this_thread::sleep_for(5ms);}
    auto s=player.state();require(!s.frame&&!s.cleanup_pending&&s.generation==generation,"native cleanup receipt");
}
}
int main(int argc,char** argv){
    try{
        require(argc==4,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));std::string mode=argv[2];auto markers=std::filesystem::path(argv[3]);
        auto uri=rtsp::parse_uri("rtsp://127.0.0.1:"+std::to_string(port)+"/live");
        std::atomic_bool owner=true;std::atomic_uint calls=0;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto provider=[&]()->RtspCredentials{++calls;return {"fixture-user","fixture-pass"};};
        NativeCameraPlayer player;
        if(mode=="preflight"){
            auto lease=make();auto wrong=uri;wrong.target="/live?token";
            reject([&]{player.start_scoped(wrong,lease,RtspScopedAuth::digest,provider);},"unsafe path");
            wrong=uri;wrong.port=port==65535?65534:port+1;
            reject([&]{player.start_scoped(wrong,lease,RtspScopedAuth::digest,provider);},"wrong endpoint");
            reject([&]{player.start_scoped(uri,lease,RtspScopedAuth::none,provider);},"none provider");
            reject([&]{player.start_scoped(uri,lease,RtspScopedAuth::digest,{});},"missing provider");
            require(!lease->receipt()&&!lease->revoked()&&calls==0&&player.state().generation==0,"invalid request consumed");
            owner=false;player.start_scoped(uri,lease,RtspScopedAuth::digest,provider);
            auto g=player.state().generation;auto end=std::chrono::steady_clock::now()+10s;
            while(!player.poll_cleanup()){require(!player.state().frame,"invalid owner frame");require(std::chrono::steady_clock::now()<end,"invalid owner worker timeout");std::this_thread::sleep_for(5ms);}
            auto result=player.state();require(!result.unavailable,"mandatory decoder unavailable on owned runner");
            require(result.generation==g&&lease->revoked()&&!lease->receipt()&&calls==0&&!result.frame,"false owner socket/provider");
            std::cout<<"PASS scoped player invalid endpoint/path/mode/owner no socket/provider\n";return 0;
        }
        auto lease=make();bool digest=mode=="digest";auto auth=digest?RtspScopedAuth::digest:RtspScopedAuth::none;
        std::function<RtspCredentials()> credentials;if(digest)credentials=provider;
        player.start_scoped(uri,lease,auth,credentials);
        const auto generation=player.state().generation;require(generation>0,"generation");
        bool red=false,blue=false;unsigned decoded=0;
        auto end=std::chrono::steady_clock::now()+15s;
        while(std::chrono::steady_clock::now()<end){
            auto state=player.state();require(state.generation==generation,"old generation");
            if(state.phase==CameraPlayPhase::failed){if(state.unavailable)throw std::runtime_error("mandatory actual H264 decoder unavailable");throw std::runtime_error(state.note);}
            auto observed=color(state);red|=observed==1;blue|=observed==2;if(observed)decoded=state.decoded;
            if(red&&blue&&decoded>=4)break;std::this_thread::sleep_for(2ms);
        }
        require(red&&blue&&decoded>=4,"actual live red+blue decoded pixels not observed");
        wait_file(markers/"sent");
        auto receipt=lease->receipt();require(receipt&&receipt->source=="127.0.0.1"&&receipt->peer==uri.host&&receipt->port==port&&receipt->interface_index&&receipt->source_port,"native exact peer/source");
        auto duplicate=make();
        reject([&]{player.start_scoped(uri,duplicate,auth,credentials);},"overlap accepted");
        require(!duplicate->receipt()&&!duplicate->revoked()&&player.state().generation==generation,"overlap changed owner");
        // Another player with same active single-use lease may not claim it,
        // nor revoke the first owner's socket during failure/cleanup.
        NativeCameraPlayer other;other.start_scoped(uri,lease,auth,credentials);
        auto other_generation=other.state().generation;reap(other,other_generation);
        require(other.state().phase==CameraPlayPhase::failed&&!lease->revoked()&&player.state().frame&&calls==(digest?1u:0u),"duplicate claim touched original owner");
        other.request_stop();require(!lease->revoked(),"duplicate stop revoked original");
        if(mode=="owner-revoke"){
            owner=false;auto limit=std::chrono::steady_clock::now()+2s;
            while(!lease->revoked()){require(std::chrono::steady_clock::now()<limit,"independent owner revoke timeout");std::this_thread::sleep_for(5ms);}
            require(!player.state().frame,"revoked native lease exposed old frame");
            // Gate the independent server's second burst AFTER the native
            // lease reports actual revocation. Attempted send may still be
            // accepted by OS or reset; neither is a decoded/published frame.
            touch(markers/"revoked");
            auto deadline=std::chrono::steady_clock::now()+8s;
            while(!std::filesystem::exists(markers/"late-attempt")){
                auto s=player.state();require(!s.frame&&s.generation==generation,"late frame while waiting for peer attempt");
                require(std::chrono::steady_clock::now()<deadline,"owned late burst attempt missing");std::this_thread::sleep_for(5ms);
            }
            require(!player.state().frame&&player.state().generation==generation,"late burst published after revoke");
            std::cout<<"PASS actual owner revoked before independent late burst attempt; no later state frame\n";
            owner=true;
        }
        auto started=std::chrono::steady_clock::now();player.request_stop();
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
        require(!player.state().frame&&player.state().phase==CameraPlayPhase::off&&elapsed<500,"immediate nonjoining frame revoke");
        reap(player,generation);require(lease->revoked(),"native lease not revoked");
        reject([&]{player.start_scoped(uri,lease,auth,credentials);},"same lease reused");
        require(calls==(digest?1u:0u),"credential provider repeated");
        std::cout<<"PASS scoped native player "<<mode<<" red+blue 64x48 actual decoded="<<decoded<<" provider="<<calls<<" generation="<<generation<<" stop_ms="<<elapsed<<" source port="<<receipt->source_port<<" signalled/reaped\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL scoped camera player: "<<e.what()<<"\n";return 1;}
}
