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
struct EventGuard{MqttEvent& event;~EventGuard(){if(event.message)mqtt::clear(*event.message);}};
}
int main(int argc,char** argv){
    try{
        require(argc==5,"fixture args");const auto port=static_cast<unsigned short>(std::stoul(argv[1]));bool tls=std::string(argv[2])=="tls";std::string scenario=argv[3];auto marker=std::filesystem::path(argv[4]);auto revoked_marker=marker;revoked_marker+=L".revoked";auto late_marker=marker;late_marker+=L".late";
        auto mode=tls?ScopedMqttTransport::tls:ScopedMqttTransport::plain;
        std::atomic_bool owner=true;std::stop_source stop;auto token=stop.get_token();unsigned providers=0;
        auto make=[&]{return RawStreamScopeLease::loopback_fixture(port,[&]{return owner.load();});};
        auto lease=make();auto provider=[&]{
            ++providers;require(lease->receipt().has_value(),"provider before actual bound receipt");
            if(scenario=="provider"||scenario=="tls-provider"){
                owner=false;until([&]{return lease->revoked()&&std::filesystem::exists(marker);},"provider gate did not close socket");
            }
            return ScopedMqttCredentials{"fixture-user","fixture-password"};
        };
        if(scenario=="preflight"){
            reject([&]{ScopedMqttClient c("127.0.0.1",port,ScopedMqttTransport::plain,true,"fixture-client",ScopedMqttAuth::credentials,provider,lease,token);},"secure plain");
            reject([&]{ScopedMqttClient c("127.0.0.1",port,ScopedMqttTransport::unspecified,false,"fixture-client",ScopedMqttAuth::none,{},lease,token);},"unspecified transport");
            reject([&]{ScopedMqttClient c("127.0.0.2",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease,token);},"wrong peer");
            reject([&]{ScopedMqttClient c("127.0.0.1",port==65535?65534:port+1,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease,token);},"wrong port");
            reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"",ScopedMqttAuth::none,{},lease,token);},"blank client");
            reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,provider,lease,token);},"none provider mismatch");
            reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::unspecified,{},lease,token);},"unspecified auth");
            reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease,{});},"no token");
            require(!lease->receipt()&&!lease->revoked()&&!providers,"preflight touched lease");
            auto stopped=make();std::stop_source s;s.request_stop();reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},stopped,s.get_token());},"prestop");
            require(stopped->revoked()&&!stopped->receipt(),"prestop wire");
            owner=false;reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::credentials,provider,lease,token);},"wrong owner");require(lease->revoked()&&!lease->receipt()&&!providers,"wrong owner wire");
            owner=true;reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,false,"fixture-client",ScopedMqttAuth::none,{},lease,token);},"wrong owner reuse");
            std::cout<<"PASS scoped MQTT preflight zero TCP/provider\n";return 0;
        }
        if(scenario=="reject"||scenario=="provider"||scenario=="tls-provider"||scenario=="session"||scenario=="auth-denied"||scenario=="missing-connack"){
            const auto before=std::chrono::steady_clock::now();
            reject([&]{ScopedMqttClient c("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::credentials,provider,lease,token);},"invalid connect accepted");
            require(lease->revoked()&&lease->receipt()&&providers==(scenario=="reject"?0:1),"connect rejection proof/provider");
            if(scenario=="provider"||scenario=="tls-provider")require(std::filesystem::exists(marker)&&!owner.load(),"provider was not actually gated");
            if(scenario=="missing-connack"){
                const auto elapsed=std::chrono::steady_clock::now()-before;
                require(elapsed>=7500ms&&elapsed<15s,"CONNACK did not hit native eight-second timer");
                std::cout<<"CONNACK native timeout ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()<<"\n";
            }
            std::cout<<"PASS scoped MQTT "<<scenario<<" source port="<<lease->receipt()->source_port<<" providers="<<providers<<"\n";return 0;
        }
        const bool authenticated=tls;
        ScopedMqttClient client("127.0.0.1",port,mode,tls,"fixture-client",authenticated?ScopedMqttAuth::credentials:ScopedMqttAuth::none,authenticated?std::function<ScopedMqttCredentials()>(provider):std::function<ScopedMqttCredentials()>{},lease,token);
        auto proof=lease->receipt();require(proof&&proof->source=="127.0.0.1"&&proof->peer=="127.0.0.1"&&proof->port==port&&proof->source_port&&proof->interface_index&&providers==unsigned(authenticated),"exact source and auth");
        std::stop_source other;other.request_stop();auto foreign=other.get_token();
        reject([&]{ScopedMqttClient duplicate("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::credentials,provider,lease,foreign);},"duplicate");
        reject([&]{(void)client.poll(foreign,100ms);},"foreign poll");
        reject([&]{client.subscribe("foreign",foreign);},"foreign subscription");
        reject([&]{client.unsubscribe("foreign",foreign);},"foreign unsubscribe");
        reject([&]{client.publish("foreign",{},true,foreign);},"foreign publish");
        reject([&]{client.close(foreign);},"foreign close");
        require(client.scoped_current(token)&&!lease->revoked()&&providers==unsigned(authenticated),"foreign disturbed original");
        auto wait_event=[&]()->MqttEvent{
            auto end=std::chrono::steady_clock::now()+8s;
            for(;;){require(std::chrono::steady_clock::now()<end,"event timeout");if(auto e=client.poll(token,200ms))return std::move(*e);}
        };
        auto ack=[&](MqttEvent::Kind kind,std::uint16_t id){auto e=wait_event();EventGuard wipe{e};require(e.kind==kind&&e.id==id&&!e.message,"exact ACK");};
        auto message=[&](std::string_view topic,mqtt::Bytes expected,bool retained=false){auto e=wait_event();EventGuard wipe{e};require(e.kind==MqttEvent::Kind::message&&e.message&&e.message->topic==topic&&e.message->payload==expected&&e.message->retained==retained,"unexpected or unauthorized message");};
        if(scenario=="wrong-ack"||scenario=="duplicate-ack"||scenario=="denied"||scenario=="qos1"||scenario=="bad-topic"||scenario=="wrong-unsuback"){
            auto id=client.subscribe("owned/#",token);
            if(scenario=="duplicate-ack"||scenario=="qos1"||scenario=="bad-topic"||scenario=="wrong-unsuback")ack(MqttEvent::Kind::subscribed,id);
            if(scenario=="wrong-unsuback")require(client.unsubscribe("owned/#",token)==2,"exact pending UNSUBSCRIBE");
            reject([&]{(void)wait_event();},"invalid packet accepted");
            require(lease->revoked(),"malformed session not sticky");
        }else if(scenario=="missing-suback"){
            auto before=std::chrono::steady_clock::now();require(client.subscribe("owned/#",token)==1,"actual pending ID");
            bool terminal=false;while(std::chrono::steady_clock::now()-before<15s){
                try{auto e=client.poll(token,200ms);require(!e,"unexpected ACK/event");}
                catch(const std::exception&){terminal=lease->revoked();break;}
            }
            const auto elapsed=std::chrono::steady_clock::now()-before;
            require(terminal&&elapsed>=9500ms&&elapsed<15s,"SUBACK did not hit native ten-second terminal timer");
            std::cout<<"SUBACK native timeout ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()<<"\n";
        }else if(scenario=="outstanding"||scenario=="outstanding-stop"){
            auto id=client.subscribe("owned/#",token);require(id,"pending ID");
            if(scenario=="outstanding-stop"){
                std::jthread signal([&](std::stop_token s){auto deadline=std::chrono::steady_clock::now()+5s;while(!s.stop_requested()&&std::chrono::steady_clock::now()<deadline){if(std::filesystem::exists(marker)){std::this_thread::sleep_for(100ms);stop.request_stop();return;}std::this_thread::sleep_for(5ms);}});
                reject([&]{(void)wait_event();},"outstanding stopped event");require(stop.stop_requested()&&lease->revoked(),"actual stop not observed");
            }else{
                until([&]{return std::filesystem::exists(marker);},"outstanding wire not observed");
                owner=false;until([&]{return lease->revoked();},"owner not revoked");
                reject([&]{(void)client.poll(token,50ms);},"late event before receipt");
            }
        }else if(scenario=="cap"){
            for(unsigned i=0;i<16;++i){auto id=client.subscribe("owned/"+std::to_string(i),token);ack(MqttEvent::Kind::subscribed,id);}
            reject([&]{client.subscribe("extra",token);},"active filter cap");
            require(client.scoped_current(token),"local cap disturbed session");client.close(token);
        }else{
            auto id=client.subscribe("owned/#",token);
            reject([&]{client.subscribe("owned/#",token);},"pending duplicate");
            reject([&]{client.publish("owned/output",{},false,token);},"publish while pending");
            ack(MqttEvent::Kind::subscribed,id);
            message("owned",{'p'});message("owned/data",{0,13,255,'x'},true);
            reject([&]{client.subscribe("owned/#",token);},"active duplicate");
            reject([&]{client.unsubscribe("absent",token);},"unapproved filter");
            auto narrow=client.subscribe("owned/+",token);ack(MqttEvent::Kind::subscribed,narrow);
            message("owned/child",{'a'});
            auto uid=client.unsubscribe("owned/#",token);
            message("owned/child",{'b'});ack(MqttEvent::Kind::unsubscribed,uid);
            message("owned/child",{'c'});
            auto narrow_uid=client.unsubscribe("owned/+",token);ack(MqttEvent::Kind::unsubscribed,narrow_uid);
            auto all=client.subscribe("#",token);ack(MqttEvent::Kind::subscribed,all);message("unrelated",{'r'});
            auto all_uid=client.unsubscribe("#",token);ack(MqttEvent::Kind::unsubscribed,all_uid);
            auto sys=client.subscribe("$SYS/#",token);ack(MqttEvent::Kind::subscribed,sys);message("$SYS/status",{'s'});
            client.publish("owned/output",mqtt::Bytes({0,'p',255}),true,token);
            client.publish("owned/output",mqtt::Bytes({'n'}),false,token);
            if(scenario=="ping"){
                auto end=std::chrono::steady_clock::now()+26s;bool ping=false;
                while(!ping){require(std::chrono::steady_clock::now()<end,"PING timeout");if(auto e=client.poll(token,200ms)){EventGuard wipe{*e};require(e->kind==MqttEvent::Kind::ping,"unexpected post-publish event");ping=true;}}
            }
            if(scenario=="ping")client.close(token);else{owner=false;until([&]{return lease->revoked();},"idle owner revoke");}
        }
        require(lease->revoked()&&!client.scoped_current(token),"terminal revoke");
        owner=true;reject([&]{client.publish("late",{},false,token);},"late publish");
        reject([&]{client.subscribe("late",token);},"late subscribe");reject([&]{(void)client.poll(token,20ms);},"late receive");
        mark(revoked_marker);until([&]{return std::filesystem::exists(late_marker);},"no actual late peer attempt");
        reject([&]{(void)client.poll(token,20ms);},"post-attempt event");
        reject([&]{ScopedMqttClient duplicate("127.0.0.1",port,mode,tls,"fixture-client",ScopedMqttAuth::none,{},lease,token);},"reconnect");
        std::cout<<"PASS scoped MQTT "<<scenario<<" source port="<<proof->source_port<<" index="<<proof->interface_index<<" providers="<<providers<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL scoped MQTT: "<<e.what()<<"\n";return 1;}
}
