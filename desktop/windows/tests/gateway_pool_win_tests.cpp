#include "contour/profile_scan_win.hpp"
#include <iostream>
#include <chrono>
#include <thread>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc!=5)throw std::runtime_error("Xray, primary port, reserve port, alternate required");
    auto port=[](const char* v){std::size_t consumed=0;auto n=std::stoul(v,&consumed);if(!n||n>65535||consumed!=std::string(v).size())throw std::runtime_error("fixture port");return std::to_string(n);};
    auto exe=std::filesystem::absolute(argv[1]);auto primary=GatewayProfile::parse("socks5://127.0.0.1:"+port(argv[2]));
    const std::string mode=argv[4];bool alternate=mode=="--alternate"||mode=="--rotate-alternate"||mode=="--score-alternate",rotate=mode=="--rotate"||mode=="--rotate-alternate",score=mode=="--score"||mode=="--score-alternate";if(!alternate&&!rotate&&!score&&std::string(argv[4])!="--xray")throw std::runtime_error("Unknown fixture");
    auto reserve=GatewayProfile::parse(std::string(alternate?"socks4a://fixture@127.0.0.1:":"socks5://127.0.0.1:")+port(argv[3]));
    NativeGateway gateway;gateway.start_pool_fixture(exe,{primary,reserve},rotate?5:0,score);
    for(int i=0;i<200&&gateway.poll()==GatewayPhase::starting;++i)std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Native stable pool not listening: "+gateway.error());
    auto binding=gateway.probe_binding();if(!binding||!binding->valid())throw std::runtime_error("Native pool owned binding unavailable");
    auto listener=gateway.port();if(rotate||score){if(rotate&&!gateway.rotation_slot())throw std::runtime_error("Rotation state not confirmed");std::cout<<"READY "<<listener<<" "<<gateway.password()<<std::endl;}else std::cout<<"READY"<<std::endl;
    std::string command;auto target=Url::parse("http://route.contour.invalid/data");
    while(std::getline(std::cin,command)){
        if(command=="STOP"){gateway.stop();if(binding->valid())throw std::runtime_error("Pool listener did not stop");std::cout<<"STOPPED"<<std::endl;return 0;}
        if(command=="RATING"&&score){auto info=gateway.rating_snapshot();if(!info||info->ratings.size()!=2)throw std::runtime_error("Rating records unavailable");std::cout<<"RATING "<<(info->preferred?std::to_string(*info->preferred):"-")<<" "<<info->ratings[0].successes<<" "<<info->ratings[1].successes<<" "<<info->ratings[0].checks<<" "<<info->ratings[1].checks<<" "<<(info->ratings[0].last_success?1:0)<<" "<<(info->ratings[1].last_success?1:0)<<std::endl;continue;}
        if(command!="PRIMARY"&&command!="RESERVE"&&command!="BLOCKED")throw std::runtime_error("Unexpected fixture request");
        if(gateway.poll()!=GatewayPhase::listening||gateway.port()!=listener||!binding->valid())throw std::runtime_error("Pool listener changed across selection");
        auto result=probe_gateway_binding(*binding,target,200,command=="BLOCKED"?"":command);
        bool match=command=="BLOCKED"?result.state==ProfileHealthState::unavailable:result.state==ProfileHealthState::reachable;
        std::cout<<(match?"MATCH":"MISS")<<std::endl;
    }
    throw std::runtime_error("Fixture disconnected without stop");
}catch(const std::exception& e){std::cerr<<"Native pool: "<<e.what()<<std::endl;return 1;}}
