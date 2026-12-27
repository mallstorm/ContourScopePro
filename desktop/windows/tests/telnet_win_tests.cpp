#include "contour/telnet_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
using namespace std::chrono_literals;
void check(bool x,const char* reason){if(!x)throw std::runtime_error(reason);}
int main(int argc,char** argv){
    try{
        if(argc!=5)return 2;auto port=static_cast<unsigned short>(std::stoi(argv[1]));bool tls=std::string(argv[2])=="tls",reject=std::string(argv[4])=="reject";auto kind=std::string(argv[3])=="telnet"?ConsoleKind::telnet:ConsoleKind::raw;std::stop_source stop;
        if(reject){try{ConsoleClient c("127.0.0.1",port,tls,kind,stop.get_token());}catch(const std::exception& e){std::cout<<"Untrusted console TLS rejected: "<<e.what()<<"\n";return 0;}return 1;}
        ConsoleClient c("127.0.0.1",port,tls,kind,stop.get_token());std::string text;
        auto deadline=std::chrono::steady_clock::now()+8s;
        while(text.find("ready!\n")==std::string::npos){check(std::chrono::steady_clock::now()<deadline,"greeting not received");text+=c.receive(stop.get_token(),100ms);}
        check(text=="ready!\n","exact stripped greeting");
        c.send_line("fixture command",stop.get_token());text.clear();
        while(text.find("done\n")==std::string::npos){check(std::chrono::steady_clock::now()<deadline,"response not received");text+=c.receive(stop.get_token(),100ms);}
        check(text=="done\n","exact response");
        std::cout<<"PASS native "<<argv[2]<<" "<<argv[3]<<" negotiation, fragmented text and explicit send\n";return 0;
    }catch(const std::exception& e){std::cerr<<"Console fixture failure: "<<e.what()<<"\n";return 1;}
}
