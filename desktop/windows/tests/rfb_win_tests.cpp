#include "contour/rfb_win.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=3)return 1;try{
        const auto port=static_cast<unsigned short>(std::stoi(argv[1]));std::string mode=argv[2];
        NativeRfb vnc;vnc.start("127.0.0.1",port,mode=="none"?"":"secret",[]{});
        auto wait=[&](auto condition){auto until=std::chrono::steady_clock::now()+std::chrono::seconds(12);while(std::chrono::steady_clock::now()<until){auto v=vnc.state();if(condition(v))return v;if(v.phase==RfbPhase::error)throw std::runtime_error(v.note);std::this_thread::sleep_for(std::chrono::milliseconds(20));}throw std::runtime_error("VNC fixture wait");};
        if(mode=="reject"){auto st=wait([](const auto& v){return v.phase==RfbPhase::error;});if(st.frame)throw std::runtime_error("Rejected login returned pixels");vnc.stop();std::cout<<"PASS rejected VNC login\n";return 0;}
        auto st=wait([](const auto& v){return v.frame&&v.frame->width==3&&v.frame->has_pixels;});
        if(st.control||st.frame->height!=2||st.frame->bgra[0]!=1||st.frame->bgra[8]!=1||st.frame->bgra[20]!=7||st.frame->bgra[3]!=255)throw std::runtime_error("Raw/CopyRect pixel mismatch");
        vnc.pointer(1,1,1);vnc.key(0xff0d,true); // must emit no input while view-only
        vnc.control(true);vnc.pointer(1,1,1);vnc.pointer(1,1,0);vnc.key(0xff0d,true);vnc.key(0xff0d,false);
        auto resized=wait([](const auto& v){return v.frame&&v.frame->width==2&&v.frame->height==2&&v.frame->has_pixels;});
        if(resized.frame->bgra[0]!=44||resized.frame->bgra[3]!=255)throw std::runtime_error("DesktopSize raw mismatch");
        vnc.stop();if(vnc.state().phase!=RfbPhase::off||vnc.state().frame)throw std::runtime_error("VNC cleanup");
        std::cout<<"PASS VNC "<<mode<<" handshake, exact pixels, CopyRect, controlled pointer/key and resize\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
