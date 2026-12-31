#include "contour/raw_stream_win.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
constexpr std::array<std::uint8_t,5> request{'p','r','o','b','e'},reply{'r','e','p','l','y'};
}
int main(int argc,char** argv){
    try{
        require(argc==5,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));bool tls=std::string(argv[2])=="tls";std::string scenario=argv[3];auto marker=std::filesystem::path(argv[4]);
        std::atomic_bool owner=true;std::stop_source stop;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        if(scenario=="preflight"){
            auto no_token=make();reject([&]{RawStream stream(no_token,false,{});},"uncancellable accepted");require(!no_token->receipt()&&!no_token->revoked(),"uncancellable socket/claim");
            auto prestopped=make();stop.request_stop();reject([&]{RawStream stream(prestopped,false,stop.get_token());},"prestop accepted");require(prestopped->revoked()&&!prestopped->receipt(),"prestop not sticky or got socket");
            std::stop_source fresh;reject([&]{RawStream stream(prestopped,false,fresh.get_token());},"prestop reused");
            auto false_owner=make();owner=false;reject([&]{RawStream stream(false_owner,false,fresh.get_token());},"wrong owner accepted");require(false_owner->revoked()&&!false_owner->receipt(),"wrong owner socket");
            owner=true;reject([&]{RawStream stream(false_owner,false,fresh.get_token());},"false owner reused after restored owner");
            LanScope foreign{"fixture invalid","192.168.188.21",24,1};foreign.guid="{fixture}";foreign.hardware=true;
            reject([&]{(void)RawStreamScopeLease::for_lan(foreign,"127.0.0.1",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});},"foreign peer accepted");
            auto wrong=RawStreamScopeLease::for_lan(foreign,"192.168.188.22",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});
            reject([&]{RawStream stream(wrong,false,fresh.get_token());},"foreign scope accepted");require(wrong->revoked()&&!wrong->receipt(),"foreign socket");
            std::cout<<"PASS preflight: wrong scope/owner/prestop/no token without sockets\n";return 0;
        }
        auto lease=make();
        if(scenario=="reject"){reject([&]{RawStream stream(lease,true,stop.get_token());},"untrusted/wrong identity accepted");require(lease->revoked()&&lease->receipt(),"TLS rejected before actual TCP proof");std::cout<<"PASS tls rejection actual source port="<<lease->receipt()->source_port<<"\n";return 0;}
        if(scenario=="gated"){
            std::jthread signal([&](std::stop_token token){auto until=std::chrono::steady_clock::now()+8s;while(!token.stop_requested()&&std::chrono::steady_clock::now()<until){if(std::filesystem::exists(marker)){owner=false;return;}std::this_thread::sleep_for(10ms);}});
            auto until=std::chrono::steady_clock::now()+5s;
            reject([&]{RawStream stream(lease,true,stop.get_token());},"gated TLS accepted");
            require(!owner.load()&&lease->revoked()&&lease->receipt()&&std::chrono::steady_clock::now()<until,"gated TLS timed out instead of owner revoke");
            std::cout<<"PASS owner revoked during actual TLS before handshake source port="<<lease->receipt()->source_port<<"\n";return 0;
        }
        {
            RawStream stream(lease,tls,stop.get_token());
            auto receipt=lease->receipt();require(receipt&&receipt->source=="127.0.0.1"&&receipt->peer=="127.0.0.1"&&receipt->port==port&&receipt->source_port&&receipt->interface_index,"exact source/peer/index");
            reject([&]{RawStream duplicate(lease,tls,stop.get_token());},"reused lease accepted");
            std::stop_source duplicate_stop;duplicate_stop.request_stop();
            reject([&]{RawStream duplicate(lease,tls,duplicate_stop.get_token());},"prestopped duplicate accepted");
            require(stream.scoped_current()&&!lease->revoked(),"duplicate revoked live lease");
            stream.send(request,stop.get_token());std::array<std::uint8_t,5> data{};size_t pos=0;
            while(pos<data.size()){auto n=stream.receive(std::span(data).subspan(pos),stop.get_token(),2s);require(n>0,"echo timeout");pos+=n;}
            require(data==reply&&stream.scoped_current(),"exact echo");
            if(scenario=="inflight"){
                std::jthread signal([&](std::stop_token token){auto until=std::chrono::steady_clock::now()+5s;while(!token.stop_requested()&&std::chrono::steady_clock::now()<until){if(std::filesystem::exists(marker)){stop.request_stop();return;}std::this_thread::sleep_for(5ms);}});
                data.fill(0x55);reject([&]{(void)stream.receive(data,stop.get_token(),7s);},"late receive allowed");
                require(stop.stop_requested()&&lease->revoked()&&!stream.scoped_current(),"inflight stop not sticky");require(data==std::array<std::uint8_t,5>{},"revoked receive buffer not cleared");
            }else{
                owner=false;auto until=std::chrono::steady_clock::now()+2s;while(!lease->revoked()&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(10ms);
                require(lease->revoked(),"idle owner monitor did not revoke");owner=true;
            }
            reject([&]{stream.send(request,stop.get_token());},"later bytes accepted");reject([&]{(void)stream.receive(data,stop.get_token(),20ms);},"later receive accepted");
            std::cout<<"PASS "<<scenario<<" "<<(tls?"TLS":"plain")<<" exact echo and sticky revoke source port="<<receipt->source_port<<" index="<<receipt->interface_index<<"\n";
        }
        std::stop_source next;reject([&]{RawStream stream(lease,tls,next.get_token());},"reconnect accepted");return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL raw fixture: "<<e.what()<<"\n";return 1;}
}
