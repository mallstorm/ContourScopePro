#include "contour/telnet_win.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
template<class F> void until(F f,const char* why){auto last=std::chrono::steady_clock::now()+8s;while(!f()){require(std::chrono::steady_clock::now()<last,why);std::this_thread::sleep_for(5ms);}}
}
int main(int argc,char** argv){
    try{
        require(argc==5,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));bool tls=std::string(argv[2])=="tls";std::string scenario=argv[3];auto marker=std::filesystem::path(argv[4]);
        std::atomic_bool owner=true;auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto lease=make();ScopedNativeConsole console;
        if(scenario=="preflight"){
            unsigned accepted=0;
            for(unsigned flags=0;flags<32;++flags){
                const bool allowed=scoped_console_line_allowed(flags&1,flags&2,flags&4,flags&8,flags&16);
                require(allowed==(flags==9),"single pending slot truth table");
                accepted+=allowed;
            }
            require(accepted==1,"only exact current idle slot");
            std::cout<<"PASS 32 scoped console generation/one-slot predicates\n";
            reject([&]{console.start("127.0.0.2",port,false,lease);},"wrong peer");
            require(!lease->receipt()&&!lease->revoked(),"invalid owner touched lease");
            owner=false;auto generation=console.start("127.0.0.1",port,false,lease);
            until([&]{return console.poll_cleanup();},"wrong owner cleanup");
            auto state=console.state();require(state.generation==generation&&state.text.empty()&&state.phase==ConsoleState::Phase::failed&&!state.cleanup_pending&&!lease->receipt()&&lease->revoked(),"wrong owner socket/publication");
            require(!console.send(generation,"late"),"wrong owner send");owner=true;
            reject([&]{console.start("127.0.0.1",port,false,lease);},"wrong owner reuse");
            owner=false;auto second=make();auto next=console.start("127.0.0.1",port,false,second);
            require(next>generation,"new generation not distinct");console.request_stop(generation);
            require(!console.send(generation,"foreign"),"old generation accepted");
            until([&]{return console.poll_cleanup();},"new generation cleanup");
            require(second->revoked()&&!second->receipt()&&console.state().generation==next&&console.state().text.empty(),"new owner zero wire");
            std::cout<<"PASS scoped console preflight zero wire\n";return 0;
        }
        auto generation=console.start("127.0.0.1",port,tls,lease);
        if(scenario=="reject"){
            until([&]{return console.poll_cleanup();},"TLS rejection cleanup");
            auto state=console.state();require(state.phase==ConsoleState::Phase::failed&&state.text.empty()&&!state.line_pending&&lease->revoked()&&lease->receipt(),"false TLS ready");
            std::cout<<"PASS native scoped console TLS reject source port="<<lease->receipt()->source_port<<"\n";return 0;
        }
        until([&]{auto s=console.state();return s.phase==ConsoleState::Phase::connected&&s.generation==generation&&s.text=="ready!\n";},"actual greeting");
        auto proof=lease->receipt();require(proof&&proof->source=="127.0.0.1"&&proof->peer=="127.0.0.1"&&proof->port==port&&proof->source_port&&proof->interface_index,"exact source/peer/index");
        auto unused=make();reject([&]{console.start("127.0.0.1",port,tls,unused);},"same worker overlap");
        require(!unused->receipt()&&!unused->revoked(),"overlap touched unrelated lease");
        ScopedNativeConsole duplicate;auto duplicate_generation=duplicate.start("127.0.0.1",port,tls,lease);
        until([&]{return duplicate.poll_cleanup();},"duplicate not reaped");
        require(duplicate.state().generation==duplicate_generation&&duplicate.state().phase==ConsoleState::Phase::failed&&duplicate.state().text.empty(),"duplicate published");
        duplicate.stop();require(!lease->revoked()&&console.state().text=="ready!\n","duplicate stop disturbed owner");
        console.request_stop(generation+1);require(!lease->revoked()&&console.state().generation==generation,"stale stop disturbed owner");
        require(!console.send(generation+1,"foreign")&&!console.send(generation,"no\nsecond")&&!console.send(generation,std::string(4097,'x')),"invalid command admitted");
        require(console.send(generation,std::string("fixture")+char(255)+" line"),"explicit line rejected");
        until([&]{auto s=console.state();return !s.line_pending&&s.text.ends_with("done\n");},"response publication");
        auto after=console.state();
        require(after.text.size()==65536&&after.text==std::string(65531,'a')+"done\n","exact bounded newest suffix");
        if(scenario=="inflight"){
            until([&]{return std::filesystem::exists(marker);},"peer waiting marker");
            const auto before=std::chrono::steady_clock::now();console.request_stop(generation);
            require(std::chrono::steady_clock::now()-before<500ms,"owner stop blocked");
        }else owner=false;
        until([&]{return lease->revoked();},"owner revoke not sticky");owner=true;
        require(console.state().text.empty()&&!console.state().line_pending,"stale output/pending published");
        require(!console.send(generation,"late"),"late line admitted");
        // Independent peer may send only after native owner sees sticky revoke
        // and empty state. Wait for its actual late-attempt receipt before
        // accepting cleanup, and inspect this same generation on both sides.
        auto revoked_marker=marker;revoked_marker+=L".revoked";
        auto late_marker=marker;late_marker+=L".late";
        {std::ofstream receipt(revoked_marker);receipt<<"revoked";require(bool(receipt),"native revoke marker");}
        until([&]{
            auto s=console.state();require(s.generation==generation&&s.text.empty()&&!s.line_pending,"late state while peer gated");
            return std::filesystem::exists(late_marker);
        },"no actual post-revoke peer attempt");
        auto late=console.state();require(late.generation==generation&&late.text.empty()&&!late.line_pending,"late output after peer attempt");
        until([&]{return console.poll_cleanup();},"native thread not signalled");
        auto end=console.state();require(end.text.empty()&&!end.line_pending&&!end.cleanup_pending&&end.generation==generation,"cleanup stale state");
        reject([&]{console.start("127.0.0.1",port,tls,lease);},"revoked lease reuse");
        // Even after the server's late data attempt, no stale publication.
        require(console.state().text.empty(),"late text");
        std::cout<<"PASS native scoped console "<<scenario<<" "<<(tls?"TLS":"plain")<<" actual suffix65536/one line/reap source port="<<proof->source_port<<" index="<<proof->interface_index<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL native scoped console: "<<e.what()<<"\n";return 1;}
}
