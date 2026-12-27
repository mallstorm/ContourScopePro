#include "contour/rdp_endpoint.hpp"
#include <iostream>
#include <cstdlib>
using namespace contour;
unsigned count=0;
void require(bool ok,const char* reason){if(!ok){std::cerr<<"FAIL "<<reason<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* why){try{f();}catch(...){++count;return;}require(false,why);}
int main(){
 auto e=rdp_endpoint(" Work.example.COM. ","3390","DOMAIN\\user",1024,768);require(e.host=="work.example.com"&&e.port==3390&&e.username=="DOMAIN\\user","explicit host");
 e=rdp_endpoint("192.168.1.2","","",1280,720);require(e.port==3389&&e.host=="192.168.1.2","default RDP port");
 require(rdp_endpoint("8.8.8.8","3389","",640,480).host=="8.8.8.8","explicit public numeric host");
 for(auto bad:{"rtsp://host","user@host","host:3389","127.1","010.0.0.1","0x7f.0.0.1","0x7f000001","999.0.0.1","1..2.3","bad-.example","bad name","site.onion","site.I2P."})reject([&]{rdp_endpoint(bad,"","",1024,768);},"ambiguous/hidden host");
 reject([]{rdp_endpoint("host","0","",1024,768);},"port zero");
 reject([]{rdp_endpoint("host","65536","",1024,768);},"port overflow");
 reject([]{rdp_endpoint("host","3389","x\r\ny",1024,768);},"control username");
 reject([]{rdp_endpoint("host","3389","",4096,2160);},"resolution bound");
 std::cout<<count<<" RDP endpoint checks passed\n";
}
