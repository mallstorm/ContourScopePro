#include "contour/telnet_win.hpp"
#include <atomic>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
}
int main(int argc,char** argv){
    try{
        require(argc==5,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));bool tls=std::string(argv[2])=="tls";std::string scenario=argv[3];auto marker=std::filesystem::path(argv[4]);
        std::atomic_bool owner=true;std::stop_source stop;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto lease=make();auto token=stop.get_token();
        if(scenario=="preflight"){
            reject([&]{ConsoleClient c("127.0.0.2",port,false,lease,token);},"wrong peer");
            reject([&]{ConsoleClient c("127.0.0.1",port==65535?65534:port+1,false,lease,token);},"wrong port");
            reject([&]{ConsoleClient c("127.0.0.1",port,false,lease,{});},"no token");
            require(!lease->receipt()&&!lease->revoked(),"invalid input touched lease");
            auto stopped=make();std::stop_source s;s.request_stop();
            reject([&]{ConsoleClient c("127.0.0.1",port,false,stopped,s.get_token());},"prestop");
            require(stopped->revoked()&&!stopped->receipt(),"prestop wire");
            reject([&]{ConsoleClient c("127.0.0.1",port,false,stopped,token);},"prestop reuse");
            owner=false;reject([&]{ConsoleClient c("127.0.0.1",port,false,lease,token);},"wrong owner");
            require(lease->revoked()&&!lease->receipt(),"wrong owner wire");
            owner=true;reject([&]{ConsoleClient c("127.0.0.1",port,false,lease,token);},"wrong owner reused");
            std::cout<<"PASS scoped Telnet preflight zero wire\n";return 0;
        }
        if(scenario=="reject"){
            reject([&]{ConsoleClient c("127.0.0.1",port,true,lease,token);},"TLS identity accepted");
            require(lease->revoked()&&lease->receipt(),"no actual TCP before TLS reject");
            std::cout<<"PASS scoped Telnet TLS reject source port="<<lease->receipt()->source_port<<"\n";return 0;
        }
        {
            ConsoleClient c("127.0.0.1",port,tls,lease,token);
            auto proof=lease->receipt();require(proof&&proof->source=="127.0.0.1"&&proof->peer=="127.0.0.1"&&proof->port==port&&proof->source_port&&proof->interface_index,"actual exact source/peer/index");
            reject([&]{ConsoleClient duplicate("127.0.0.1",port,tls,lease,token);},"duplicate");
            require(c.scoped_current(),"duplicate disturbed original");
            std::stop_source foreign_token;foreign_token.request_stop();
            reject([&]{(void)c.receive(foreign_token.get_token(),100ms);},"foreign token receive");
            reject([&]{c.send_line("foreign token",foreign_token.get_token());},"foreign token send");
            require(c.scoped_current()&&!lease->revoked(),"foreign token disturbed original");

            auto until=std::chrono::steady_clock::now()+8s;std::string text;
            while(text!="ready!\n"){require(std::chrono::steady_clock::now()<until,"greeting deadline");text+=c.receive(token,100ms);}
            reject([&]{c.send_line("no\nsecond",token);},"multiline allowed");
            reject([&]{c.send_line(std::string(4097,'x'),token);},"oversize allowed");
            c.send_line(std::string("fixture")+char(255)+" line",token);text.clear();
            while(text!="done\n"){require(std::chrono::steady_clock::now()<until,"response deadline");text+=c.receive(token,100ms);}
            if(scenario=="partial"){
                // Peer sent an incomplete WILL and UTF8 tail. Receive while
                // still current, then stop owner before final option byte.
                while(!std::filesystem::exists(marker)){require(std::chrono::steady_clock::now()<until,"partial marker");require(c.receive(token,100ms).empty(),"unexpected partial output");}
                require(c.receive(token,200ms).empty(),"partial output");owner=false;
            }else if(scenario=="inflight"){
                std::jthread signal([&](std::stop_token s){while(!s.stop_requested()&&std::chrono::steady_clock::now()<until){if(std::filesystem::exists(marker)){stop.request_stop();return;}std::this_thread::sleep_for(5ms);}});
                reject([&]{(void)c.receive(token,7s);},"inflight receive not refused");require(stop.stop_requested(),"not actual stop");
            }else owner=false;
            while(!lease->revoked()&&std::chrono::steady_clock::now()<until)std::this_thread::sleep_for(10ms);
            require(lease->revoked()&&!c.scoped_current(),"sticky revoke not observed");owner=true;
            reject([&]{c.send_line("late",token);},"later command");
            reject([&]{(void)c.receive(token,20ms);},"later output");
            std::cout<<"PASS scoped Telnet "<<scenario<<" "<<(tls?"TLS":"plain")<<" exact negotiation/explicit line/stop source port="<<proof->source_port<<" index="<<proof->interface_index<<"\n";
        }
        std::stop_source next;reject([&]{ConsoleClient c("127.0.0.1",port,tls,lease,next.get_token());},"reconnect");
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL scoped Telnet: "<<e.what()<<"\n";return 1;}
}
