#include "contour/mqtt_win.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject(F f,const char* why){bool refused=false;try{f();}catch(...){refused=true;}require(refused,why);}
template<class F>void until(F f,const char* why,std::chrono::milliseconds timeout=8s){auto end=std::chrono::steady_clock::now()+timeout;while(!f()){require(std::chrono::steady_clock::now()<end,why);std::this_thread::sleep_for(5ms);}}
void mark(const std::filesystem::path& path){std::ofstream f(path);f<<"owned";require(bool(f),"marker");}
using Op=ScopedMqttOperation;using Result=ScopedMqttOperationResult;using Phase=MqttState::Phase;
}
int main(int argc,char** argv){
    try{
        require(argc==5,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));bool tls=std::string(argv[2])=="tls";std::string scenario=argv[3];auto marker=std::filesystem::path(argv[4]);
        auto path=[&](const wchar_t* suffix){auto p=marker;p+=suffix;return p;};
        auto mode=tls?ScopedMqttTransport::tls:ScopedMqttTransport::plain;
        std::atomic_bool owner=true;std::atomic_uint providers=0;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto lease=make();auto provider=[&]{
            ++providers;require(lease->receipt().has_value(),"provider before actual bound receipt");
            if(scenario=="tls-provider-stop"){mark(path(L".provider"));until([&]{return lease->revoked()&&std::filesystem::exists(path(L".provider-eof"));},"provider did not observe abrupt EOF");}
            return ScopedMqttCredentials{"fixture-user","fixture-password"};
        };
        ScopedNativeMqtt worker;
        if(scenario=="preflight"){
            unsigned admit=0;for(unsigned bits=0;bits<32;++bits){bool allowed=scoped_mqtt_slot_allowed(bits&1,bits&2,bits&4,bits&8,bits&16);require(allowed==(bits==9),"slot truth table");admit+=allowed;}require(admit==1,"one slot");
            unsigned checks=0;for(unsigned op=0;op<4;++op)for(unsigned r=0;r<6;++r)for(unsigned a=0;a<3;++a)for(unsigned k=0;k<4;++k)for(unsigned b=0;b<3;++b){
                bool expected=r==2&&a&&a==b&&((op==1&&k==1)||(op==2&&k==2));
                require(scoped_mqtt_ack_matches(static_cast<Op>(op),static_cast<Result>(r),a,static_cast<MqttEvent::Kind>(k),b)==expected,"matched ACK truth table");++checks;
            }
            std::cout<<"PASS 32 scoped MQTT slot and "<<checks<<" exact ACK predicates\n";
            reject([&]{worker.start("127.0.0.2",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease);},"wrong peer");
            reject([&]{worker.start("127.0.0.1",port,ScopedMqttTransport::plain,true,"fixture-client",ScopedMqttAuth::none,{},lease);},"secure plain");
            require(!lease->receipt()&&!lease->revoked(),"preflight touched lease");
            owner=false;auto generation=worker.start("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::credentials,provider,lease);
            until([&]{return worker.poll_cleanup();},"wrong owner cleanup");
            auto state=worker.state();require(state.generation==generation&&state.text.empty()&&state.phase==Phase::failed&&!state.cleanup_pending&&!lease->receipt()&&lease->revoked()&&!providers,"wrong owner wire/state");
            require(!worker.submit(generation,Op::publish,"late","no"),"wrong owner op");owner=true;
            reject([&]{worker.start("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease);},"wrong owner reuse");
            owner=false;auto second=make();auto next=worker.start("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},second);
            require(next>generation,"generation did not change");worker.request_stop(generation);require(!worker.submit(generation,Op::subscribe,"foreign"),"old generation op");
            until([&]{return worker.poll_cleanup();},"new generation cleanup");require(second->revoked()&&!second->receipt()&&worker.state().generation==next,"new owner zero wire");
            std::cout<<"PASS native scoped MQTT preflight zero TCP/provider\n";return 0;
        }
        auto generation=worker.start("127.0.0.1",port,mode,tls,"fixture-client",tls?ScopedMqttAuth::credentials:ScopedMqttAuth::none,tls?std::function<ScopedMqttCredentials()>(provider):std::function<ScopedMqttCredentials()>{},lease);
        if(scenario=="reject"||scenario=="tls-provider-stop"){
            if(scenario=="tls-provider-stop"){
                until([&]{return std::filesystem::exists(path(L".provider"));},"actual provider entry");
                require(worker.state().phase==Phase::connecting&&!worker.submit(generation,Op::publish,"early","no"),"premature owner ready");
                auto before=std::chrono::steady_clock::now();worker.request_stop(generation);require(std::chrono::steady_clock::now()-before<500ms,"provider stop joined");
            }
            until([&]{return worker.poll_cleanup();},"TLS rejection/provider cleanup");
            auto state=worker.state();require(state.phase!=Phase::connected&&state.text.empty()&&!state.operation_pending&&lease->revoked()&&lease->receipt()&&providers==(scenario=="reject"?0:1),"false ready/provider");
            std::cout<<"PASS native scoped MQTT "<<scenario<<" source port="<<lease->receipt()->source_port<<" providers="<<providers<<"\n";return 0;
        }
        until([&]{auto s=worker.state();return s.phase==Phase::connected&&s.generation==generation;},"actual CONNACK ready");
        auto proof=lease->receipt();require(proof&&proof->source=="127.0.0.1"&&proof->peer=="127.0.0.1"&&proof->port==port&&proof->source_port&&proof->interface_index&&providers==unsigned(tls),"exact source and auth");
        auto unused=make();reject([&]{worker.start("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::none,{},unused);},"same worker overlap");
        require(!unused->receipt()&&!unused->revoked(),"overlap touched unused lease");
        ScopedNativeMqtt duplicate;auto duplicate_generation=duplicate.start("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::none,{},lease);
        until([&]{return duplicate.poll_cleanup();},"duplicate not reaped");
        require(duplicate.state().generation==duplicate_generation&&duplicate.state().phase==Phase::failed&&duplicate.state().text.empty(),"duplicate published");duplicate.stop();
        worker.request_stop(generation+1);require(!lease->revoked()&&worker.state().phase==Phase::connected,"stale stop/duplicate disturbed owner");
        require(!worker.submit(generation+1,Op::subscribe,"foreign")&&!worker.submit(generation,Op::publish,"bad/#","no")&&!worker.submit(generation,Op::subscribe,"owned/#","unexpected",true),"invalid queue admission");
        auto serial=worker.submit(generation,Op::subscribe,"owned/#");require(serial&&*serial==1,"first explicit operation");
        until([&]{auto s=worker.state();return std::filesystem::exists(path(L".sub"))&&s.operation_pending&&s.result==Result::waiting_ack&&s.pending_id==1&&s.operation_serial==*serial;},"actual pending SUBSCRIBE");
        require(!worker.submit(generation,Op::publish,"owned/output","blocked")&&worker.state().confirmed_filters==0&&worker.state().received==0,"pending occupied/preACK exposed");
        if(scenario=="missing-suback"){
            const auto before=std::chrono::steady_clock::now();
            until([&]{return lease->revoked();},"native ACK timeout not terminal",13s);
            require(std::chrono::steady_clock::now()-before>=9s&&worker.state().phase==Phase::failed,"native ACK timer/terminal state");
        }else if(scenario=="outstanding"||scenario=="outstanding-stop"){
            if(scenario=="outstanding-stop"){auto before=std::chrono::steady_clock::now();worker.request_stop(generation);require(std::chrono::steady_clock::now()-before<500ms,"stop joined");}
            else owner=false;
        }else{
            mark(path(L".sub-go"));
            until([&]{auto s=worker.state();return s.result==Result::confirmed&&!s.operation_pending&&s.last_ack_id==1&&s.confirmed_filters==1&&s.received>=2;},"actual SUBACK and data");
            auto first=worker.state();
            const std::string expected="owned/data · retain | HEX \\x00\\x0D\\xFF\\x78\nowned/\\xE2\\x80\\xAE | ok\n";
            require(first.received==2&&first.text==expected,"sanitized preview or unauthorized data");
            mark(path(L".bulk-go"));
            until([&]{return worker.state().received>=152;},"actual bulk messages");
            auto bulk=worker.state();std::string all=expected;for(int i=0;i<150;++i)all+="owned/bulk | "+std::string(512,'a')+"\n";
            require(bulk.received==152&&bulk.text.size()==65536&&bulk.text==all.substr(all.size()-65536),"bounded exact preview suffix");
            auto duplicate_serial=worker.submit(generation,Op::subscribe,"owned/#");require(duplicate_serial&&*duplicate_serial==2,"local duplicate queued");
            until([&]{auto s=worker.state();return s.operation_serial==2&&s.result==Result::rejected&&!s.operation_pending&&s.confirmed_filters==1;},"local duplicate not rejected");
            serial=worker.submit(generation,Op::unsubscribe,"owned/#");require(serial&&*serial==3,"explicit unsubscribe");
            until([&]{auto s=worker.state();return std::filesystem::exists(path(L".unsub"))&&s.operation_pending&&s.result==Result::waiting_ack&&s.pending_id==2&&s.operation_serial==3;},"actual pending UNSUBSCRIBE");
            require(!worker.submit(generation,Op::publish,"owned/output","blocked")&&worker.state().received==152,"occupied/unsub suppression");mark(path(L".unsub-go"));
            until([&]{auto s=worker.state();return s.result==Result::confirmed&&!s.operation_pending&&s.last_ack_id==2&&s.confirmed_filters==0;},"actual UNSUBACK");
            serial=worker.submit(generation,Op::publish,"owned/output",std::string("\x00p\xff",3),true);require(serial&&*serial==4,"explicit retain");
            until([&]{auto s=worker.state();return s.operation_serial==4&&s.result==Result::sent_qos0&&!s.operation_pending&&!s.last_ack_id;},"QoS0 no ACK result");
            serial=worker.submit(generation,Op::publish,"owned/output","n",false);require(serial&&*serial==5,"explicit nonretain");
            until([&]{auto s=worker.state();return std::filesystem::exists(path(L".published"))&&s.operation_serial==5&&s.result==Result::sent_qos0&&!s.operation_pending&&!s.last_ack_id;},"actual nonretain no ACK");
            require(worker.state().received==152,"post-unsubscribe data leaked");
            if(tls){auto before=std::chrono::steady_clock::now();worker.request_stop(generation);require(std::chrono::steady_clock::now()-before<500ms,"stop joined");}
            else owner=false;
        }
        until([&]{return lease->revoked();},"owner not revoked");owner=true;
        auto empty=[&]{auto s=worker.state();return s.generation==generation&&s.text.empty()&&!s.operation_pending&&!s.received&&!s.confirmed_filters&&!s.pending_id&&!s.last_ack_id;};
        require(empty()&&!worker.submit(generation,Op::publish,"late","no"),"late publication/operation");
        mark(path(L".revoked"));until([&]{require(empty(),"state during late gate");return std::filesystem::exists(path(L".late"));},"actual late attempt");
        require(empty(),"post-attempt stale state");until([&]{return worker.poll_cleanup();},"native worker not reaped");
        require(empty()&&!worker.state().cleanup_pending,"stale cleanup");
        reject([&]{worker.start("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::none,{},lease);},"reconnect");
        std::cout<<"PASS native scoped MQTT "<<scenario<<" source port="<<proof->source_port<<" index="<<proof->interface_index<<" providers="<<providers<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL native scoped MQTT: "<<e.what()<<"\n";return 1;}
}
