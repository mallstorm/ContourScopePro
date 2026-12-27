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
int main(int argc,char** argv){
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 2;struct Com{~Com(){CoUninitialize();}} com;
    try{
        if(argc!=3)return 2;auto uri=rtsp::parse_uri(argv[1]);std::string mode=argv[2];std::unique_ptr<H264Decoder> decode;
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
