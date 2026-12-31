#include "contour/rtsp_client_win.hpp"
#include "contour/raw_stream_win.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <stdexcept>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
rtp::Bytes hex(std::string_view s){rtp::Bytes b;for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s.substr(i,2)),nullptr,16)));return b;}
rtp::Bytes expected(unsigned i){
    constexpr std::string_view idrs[]={
        "6588843a118a000218f1c00040f63800087949c9c9d75d75d75d75e0",
        "658882013a118a0002b7f1c00048e638000b6b49c9c9d75d75d75d75e0",
        "65888404e84628000d5fc700016d68e00021f32727275d75d75d75d780",
        "658882013a118a000357f1c0005b5a3800087cc9c9c9d75d75d75d75e0"};
    auto data=hex("000000016742c00adc47b0110000030001000003000a8f1227800000000168ce0fc800000001");
    auto frame=hex(idrs[i]);data.insert(data.end(),frame.begin(),frame.end());return data;
}
void touch(const std::filesystem::path& p){std::ofstream f(p,std::ios::binary);if(!f)throw std::runtime_error("owned marker");f<<"1";}
void wait_file(const std::filesystem::path& p,std::chrono::milliseconds timeout){auto end=std::chrono::steady_clock::now()+timeout;while(!std::filesystem::exists(p)){if(std::chrono::steady_clock::now()>=end)throw std::runtime_error("owned gate timeout");std::this_thread::sleep_for(5ms);}}
}
int main(int argc,char** argv){
    try{
        require(argc==4,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));std::string mode=argv[2];auto markers=std::filesystem::path(argv[3]);
        std::atomic_bool owner=true;std::atomic_uint calls=0;std::stop_source stop;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto uri=rtsp::parse_uri("rtsp://127.0.0.1:"+std::to_string(port)+"/live");
        auto provider=[&]()->RtspCredentials{
            ++calls;
            if(mode=="provider-revoke"){touch(markers/"provider");wait_file(markers/"release",5s);}
            return {"fixture-user","fixture-pass"};
        };
        if(mode=="preflight"){
            auto lease=make();auto wrong=uri;wrong.host="127.0.0.2";
            reject([&]{RtspSession s(wrong,lease,RtspScopedAuth::digest,provider,stop.get_token());},"foreign peer");
            wrong=uri;wrong.port=port==65535?65534:port+1;
            reject([&]{RtspSession s(wrong,lease,RtspScopedAuth::digest,provider,stop.get_token());},"wrong port");
            for(auto path:{"/a/../b","/a?secret","/a%20","//other","/a@x","/a<bad","/a[bad]"}){wrong=uri;wrong.target=path;reject([&]{RtspSession s(wrong,lease,RtspScopedAuth::digest,provider,stop.get_token());},"unsafe path");}
            reject([&]{RtspSession s(uri,lease,RtspScopedAuth::none,provider,stop.get_token());},"None provider");
            reject([&]{RtspSession s(uri,lease,RtspScopedAuth::digest,{},stop.get_token());},"missing Digest provider");
            reject([&]{RtspSession s(uri,lease,RtspScopedAuth::none,{},{});},"no owner token");
            require(!lease->receipt()&&!lease->revoked()&&calls==0,"invalid request consumed/released");
            auto stopped=make();stop.request_stop();reject([&]{RtspSession s(uri,stopped,RtspScopedAuth::digest,provider,stop.get_token());},"prestop");
            require(stopped->revoked()&&!stopped->receipt()&&calls==0,"prestop not sticky");
            auto invalid=make();std::stop_source fresh;owner=false;reject([&]{RtspSession s(uri,invalid,RtspScopedAuth::digest,provider,fresh.get_token());},"owner false");
            require(invalid->revoked()&&!invalid->receipt()&&calls==0,"false owner socket/provider");
            std::cout<<"PASS scoped RTSP preflight no connection or credential provider\n";return 0;
        }
        auto lease=make();
        bool use_digest=mode=="digest"||mode=="digest-late"||mode=="unsupported-algorithm"||mode=="unsupported-qop"||mode=="digest-none"||mode=="rechallenge"||mode=="basic"||mode=="partial-challenge"||mode=="provider-revoke";
        auto auth=use_digest?RtspScopedAuth::digest:RtspScopedAuth::none;
        std::function<RtspCredentials()> credentials;if(use_digest)credentials=provider;
        const bool positive=mode=="none"||mode=="digest"||mode=="digest-late"||mode=="queued-revoke"||mode=="idle-revoke";
        if(!positive){
            std::jthread signal;
            if(mode=="partial-challenge"||mode=="provider-revoke"){
                signal=std::jthread([&](std::stop_token token){auto deadline=std::chrono::steady_clock::now()+8s;while(!token.stop_requested()&&std::chrono::steady_clock::now()<deadline){if(std::filesystem::exists(markers/"revoke")){owner=false;return;}std::this_thread::sleep_for(5ms);}});
            }
            reject([&]{RtspSession s(uri,lease,auth,credentials,stop.get_token());},"negative RTSP accepted");
            unsigned wanted=(mode=="rechallenge"||mode=="provider-revoke")?1:0;
            require(lease->revoked()&&lease->receipt()&&calls==wanted,"negative receipt/provider count");
            if(mode=="partial-challenge"||mode=="provider-revoke")require(!owner.load(),"owner revoke not observed");
            std::cout<<"PASS scoped RTSP "<<mode<<" provider="<<calls<<" source port="<<lease->receipt()->source_port<<"\n";return 0;
        }
        {
            RtspSession session(uri,lease,auth,credentials,stop.get_token());
            auto receipt=lease->receipt();require(receipt&&receipt->source=="127.0.0.1"&&receipt->peer==uri.host&&receipt->port==port&&receipt->interface_index&&receipt->source_port,"exact local TCP receipt");
            reject([&]{RtspSession duplicate(uri,lease,auth,credentials,stop.get_token());},"duplicate accepted");require(!lease->revoked(),"duplicate revoked live session");
            std::stop_source other;reject([&]{(void)session.receive(other.get_token(),5ms);},"foreign owner borrowed frames");require(!lease->revoked(),"foreign receive closed session");
            unsigned target=(mode=="queued-revoke"||mode=="idle-revoke")?1:4,got=0;
            auto deadline=std::chrono::steady_clock::now()+5s;
            while(got<target&&std::chrono::steady_clock::now()<deadline){
                auto frame=session.receive(stop.get_token(),200ms);if(!frame)continue;
                require(frame->timestamp==90000+got*18000&&frame->idr&&frame->annexb==expected(got),"exact independent H264 AU");++got;
            }
            require(got==target&&session.lost()==0&&!session.take_audio(stop.get_token())&&calls==(use_digest?1u:0u),"exact H264 only/provider count");
            if(mode=="queued-revoke"||mode=="idle-revoke"){
                touch(markers/"first");wait_file(markers/"sent",3s);
                if(mode=="queued-revoke")stop.request_stop();else owner=false;
                auto until=std::chrono::steady_clock::now()+2s;
                while(!lease->revoked()&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(5ms);
                require(lease->revoked(),"revoke not observed");owner=true;
                reject([&]{(void)session.receive(stop.get_token(),50ms);},"late AU published");
                require(!session.take_audio(stop.get_token()),"late audio");
            }
            session.close();require(lease->revoked(),"close scope not sticky");
            std::cout<<"PASS scoped RTSP "<<mode<<" H264="<<got<<" provider="<<calls<<" source port="<<receipt->source_port<<"\n";
        }
        std::stop_source next;reject([&]{RtspSession retry(uri,lease,auth,credentials,next.get_token());},"lease reused after close");
        require(calls==(use_digest?1u:0u),"reused provider");return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL owned scoped RTSP "<<e.what()<<"\n";return 1;}
}
