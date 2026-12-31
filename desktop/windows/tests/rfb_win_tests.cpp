#include "contour/rfb_win.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>
#include <chrono>
#include <atomic>
#include <filesystem>
#include <fstream>
using namespace contour;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject(F f,const char* why){bool failed=false;try{f();}catch(...){failed=true;}require(failed,why);}
template<class F> void await(F f,const char* why){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(8);while(!f()&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(std::chrono::milliseconds(15));require(f(),why);}
int scoped(int argc,char** argv){
    require(argc==4,"scoped fixture args");auto port=static_cast<unsigned short>(std::stoi(argv[1]));std::string mode=argv[2];std::filesystem::path dir=argv[3];
    auto marker=[&](const char* name){return std::filesystem::exists(dir/name);};
    auto fresh=[&]{return RfbScopeLease::loopback_fixture(port,[]{return true;});};
    auto receipt=[&](const std::shared_ptr<RfbScopeLease>& lease){
        auto r=lease->receipt();require(r&&r->source=="127.0.0.1"&&r->peer=="127.0.0.1"&&r->port==port&&r->source_port&&r->interface_index,"exact source/peer/interface/port receipt missing");
        await([&]{return marker("peer");},"actual fixture peer not recorded");std::ifstream input(dir/"peer");unsigned observed=0;input>>observed;require(observed==r->source_port,"actual server peer differs from socket receipt");return *r;
    };
    std::atomic_bool owner=true,entered=false,release=false,provider_receipt=false;std::atomic_uint releases=0;
    NativeRfb vnc;struct ReleaseGate{std::atomic_bool& flag;~ReleaseGate(){flag.store(true);}} release_on_error{release};
    if(mode=="scoped-preflight"){
        auto stopped=fresh();stopped->revoke();reject([&]{vnc.start_scoped(stopped,RfbAuthMode::none,{},[]{});},"pre-revoked scope accepted");require(!stopped->receipt(),"pre-revoked scope got socket");
        auto invalid=RfbScopeLease::loopback_fixture(port,[]{return false;});vnc.start_scoped(invalid,RfbAuthMode::none,{},[]{});await([&]{return invalid->revoked();},"false owner was not revoked");vnc.stop();require(!invalid->receipt(),"false owner got socket");
        LanScope wrong_scope{"owned wrong scope","192.168.188.13",24,1};wrong_scope.guid="{fixture}";wrong_scope.hardware=true;
        reject([&]{(void)RfbScopeLease::for_lan(wrong_scope,"127.0.0.1",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});},"foreign production peer accepted");
        auto wrong=RfbScopeLease::for_lan(wrong_scope,"192.168.188.22",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});
        vnc.start_scoped(wrong,RfbAuthMode::none,{},[]{});await([&]{return wrong->revoked();},"nonexistent physical owner was not revoked");vnc.stop();require(!wrong->receipt(),"wrong physical owner got socket");
        auto mismatch=fresh();reject([&]{vnc.start_scoped(mismatch,RfbAuthMode::none,[]{return std::string("secret");},[]{});},"None accepted credential provider");reject([&]{vnc.start_scoped(mismatch,RfbAuthMode::classic_password,{},[]{});},"password mode accepted missing provider");require(!mismatch->receipt(),"invalid auth mode got socket");
        std::cout<<"PASS scoped VNC pre-revoke, wrong owner/physical scope and invalid mode fail before socket\n";return 0;
    }
    const bool password=mode=="scoped-auth"||mode=="scoped-challenge"||mode=="scoped-provider"||mode=="scoped-password-refused";
    auto lease=RfbScopeLease::loopback_fixture(port,[&]{return owner.load();});
    std::function<std::string()> provider;
    if(password)provider=[&,lease]{
        ++releases;auto r=lease->receipt();provider_receipt=r&&r->source=="127.0.0.1"&&r->peer=="127.0.0.1"&&r->port==port&&r->source_port&&r->interface_index;entered=true;
        if(mode=="scoped-provider")await([&]{return release.load();},"held provider timeout");return std::string("secret");
    };
    vnc.start_scoped(lease,password?RfbAuthMode::classic_password:RfbAuthMode::none,std::move(provider),[]{});
    if(mode=="scoped-password-refused"||mode=="scoped-none-refused"){
        await([&]{return vnc.state().phase==RfbPhase::error;},"selected security mode refusal missing");require(!vnc.state().frame&&releases.load()==0&&lease->revoked(),"rejected mode produced credential/frame");receipt(lease);vnc.stop();
    }else if(mode=="scoped-challenge"){
        await([&]{return marker("gated");},"partial challenge not reached");receipt(lease);require(releases.load()==0,"provider invoked before complete selected challenge");vnc.request_stop_scoped();require(lease->revoked()&&!vnc.state().frame,"challenge revoke not immediate");vnc.stop();require(releases.load()==0,"provider invoked after revoke");
    }else if(mode=="scoped-provider"){
        try{await([&]{return entered.load();},"same-socket provider not entered");receipt(lease);require(provider_receipt&&releases.load()==1,"provider lacked actual receipt");}catch(...){lease->revoke();release=true;throw;}
        lease->revoke();require(!vnc.state().frame,"provider-gated revoke left visible frame");await([&]{return marker("closed");},"exact socket did not close while provider was still held");require(!release.load(),"provider was released before server EOF");release=true;vnc.stop();
    }else{
        await([&]{auto st=vnc.state();return st.frame&&st.frame->width==3&&st.frame->has_pixels;},"scoped initial pixels missing");
        auto initial=vnc.state();require(initial.frame&&initial.frame->height==2&&initial.frame->bgra[0]==1&&initial.frame->bgra[8]==1&&initial.frame->bgra[20]==7&&initial.frame->bgra[3]==255&&!initial.control,"scoped raw/CopyRect pixels or initial view-only mismatch");initial.frame.reset();
        receipt(lease);require(releases.load()==(password?1u:0u)&&(!password||provider_receipt),"credential provider count/receipt mismatch");
        // Even direct callers cannot turn E1 into a remote control channel.
        vnc.control(true);vnc.pointer(1,1,1);vnc.key(0xff0d,true);vnc.release_inputs();vnc.control(false);require(!vnc.state().control,"scoped control unexpectedly enabled");
        NativeRfb duplicate;reject([&]{duplicate.start_scoped(lease,RfbAuthMode::none,{},[]{});},"live lease reuse accepted");require(!lease->revoked(),"duplicate revoked live session");{std::ofstream ready(dir/"client-pixels");ready<<"verified";}  // fixture independently waits before next update
        if(mode=="scoped-inflight"){
            await([&]{return marker("gated");},"partial framebuffer not reached");owner=false;await([&]{return lease->revoked();},"in-flight owner drift was not sticky");owner=true;
        }else{
            await([&]{auto st=vnc.state();return st.frame&&st.frame->width==2&&st.frame->height==2&&st.frame->bgra[0]==44&&st.frame->bgra[3]==255;},"scoped resize pixels missing");
            await([&]{return marker("settled");},"actual final owned refresh absent");lease->revoke();
        }
        require(lease->revoked()&&!vnc.state().frame,"revocation left accessible frame");vnc.pointer(1,1,1);vnc.key(0xff0d,true);vnc.release_inputs();vnc.stop();
    }
    await([&]{return marker("closed");},"exact server EOF missing");require(lease->revoked()&&!vnc.state().frame,"terminal frame still available");
    reject([&]{vnc.start_scoped(lease,RfbAuthMode::none,{},[]{});},"terminal lease reused");
    std::cout<<"PASS scoped VNC "<<mode<<" exact receipt, auth mode/provider and terminal revoke; no reconnect or control\n";return 0;
}
}
int main(int argc,char** argv){
    if(argc==4&&std::string(argv[2]).starts_with("scoped-")){try{return scoped(argc,argv);}catch(const std::exception& e){std::cerr<<"Scoped VNC fixture: "<<e.what()<<"\n";return 1;}}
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
