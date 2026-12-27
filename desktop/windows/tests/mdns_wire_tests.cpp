#include "contour/mdns_wire.hpp"
#include <iostream>
#include <stdexcept>
#include <random>
#include <algorithm>
using namespace contour;
unsigned n=0;void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++n;}
template<class F>void reject(F f,const char* why){try{f();}catch(const std::invalid_argument&){++n;return;}throw std::runtime_error(why);}
using B=std::vector<std::uint8_t>;
void push16(B& b,unsigned v){b.push_back(v>>8);b.push_back(v&255);}
void push32(B& b,unsigned v){push16(b,v>>16);push16(b,v);}
void append(B& b,const B& a){b.insert(b.end(),a.begin(),a.end());}
B ptr(std::size_t offset){return{static_cast<std::uint8_t>(0xc0|(offset>>8)),static_cast<std::uint8_t>(offset)};}
B name(std::initializer_list<std::string> labels){B b;for(const auto& l:labels){b.push_back(static_cast<std::uint8_t>(l.size()));b.insert(b.end(),l.begin(),l.end());}b.push_back(0);return b;}
std::size_t record(B& b,const B& owner,unsigned type,const B& data,unsigned ttl=120){append(b,owner);push16(b,type);push16(b,0x8001);push32(b,ttl);push16(b,static_cast<unsigned>(data.size()));auto at=b.size();append(b,data);return at;}
int main(){try{
 auto type=mdns_type("_http._tcp.local.");auto q=mdns_ptr_query(type,0x1234);require(q[0]==0x12&&q[1]==0x34&&q[5]==1&&q.back()==1,"legacy unicast query");
 auto b=q;b[2]=0x84;b[7]=1;b[11]=3;
 B label{5,'M','e','d','i','a'};append(label,ptr(12));auto inst=record(b,ptr(12),12,label);
 B srv{0,0,0,0,0x1f,0x90};append(srv,name({"box","local"}));auto target=record(b,ptr(inst),33,srv)+6;
 record(b,ptr(target),1,{192,168,1,7});record(b,ptr(inst),16,{3,'a','=','b'});
 auto response=mdns_response(b,0x1234,type);require(response.records.size()==3,"PTR, SRV and A retained; TXT not retained");
 auto services=mdns_services(response.records,{type});require(services.size()==1&&services[0].port==8080&&services[0].ipv4==std::vector<std::string>{"192.168.1.7"},"actual service tuple");
 require(mdns_display(services[0].instance)=="Media._http._tcp.local","service label");
 require(mdns_key({"HOST","local"})==mdns_key({"host","LOCAL"}),"case insensitive DNS keys");
 require(mdns_display({"Камера","local"})=="Камера.local","Unicode device name");require(mdns_display({"x\x01","local"})!="x\x01.local","control escaped");
 require(mdns_services(response.records,{mdns_type("_ssh._tcp.local")}).empty(),"unrequested service excluded");
 auto mixed=response.records;auto other=mixed[1];other.port=999; mixed.push_back(other);auto ambiguous=mdns_services(mixed,{type});require(ambiguous.size()==1&&ambiguous[0].port==0&&ambiguous[0].ipv4.empty(),"ambiguous SRV not claimed");
 auto goodbye=response.records;goodbye[0].ttl=0;require(mdns_services(goodbye,{type}).empty(),"TTL goodbye not active");
 reject([&]{mdns_response(b,0x1235,type);},"wrong transaction");
 reject([&]{mdns_response(b,0x1234,mdns_type("_ssh._tcp.local"));},"wrong question");
 auto loop=b;loop[inst]=0xc0;loop[inst+1]=static_cast<std::uint8_t>(inst);reject([&]{mdns_response(loop,0x1234,type);},"compression loop");
 auto truncated=b;truncated[2]|=2;reject([&]{mdns_response(truncated,0x1234,type);},"TC response");
 for(auto bad:{"_http._tcp.local..","host.local","_bad._tcp.example","_bad..local"})reject([&]{mdns_type(bad);},"invalid service type");
 for(std::size_t i=0;i<b.size();++i)reject([&]{mdns_response(std::span<const std::uint8_t>(b.data(),i),0x1234,type);},"truncated prefix");
 std::mt19937 rng(5);for(int i=0;i<4096;i++){B x(rng()%256);for(auto& byte:x)byte=static_cast<std::uint8_t>(rng());try{auto r=mdns_response(x,0x1234,type);require(r.records.size()<=256,"bounded record count");}catch(const std::invalid_argument&){}}
 std::cout<<n<<" DNS-SD checks and 4096 malformed inputs passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
