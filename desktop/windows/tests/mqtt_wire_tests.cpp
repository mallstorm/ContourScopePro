#include "contour/mqtt_wire.hpp"
#include <iostream>
#include <cstdlib>
#include <stdexcept>
using namespace contour::mqtt;
int count=0;
void check(bool v,const char* s){if(!v){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* s){try{f();}catch(const std::runtime_error&){++count;return;}check(false,s);}
int main(){
    check(valid_utf8("test")&&valid_utf8("\xd0\xa2\xd0\xb5\xd1\x81\xd1\x82")&&!valid_utf8("\xc0\x80")&&!valid_utf8("\xed\xa0\x80")&&!valid_utf8("\xf4\x90\x80\x80")&&!valid_utf8("\xef\xbf\xbe"),"utf-8");
    check(valid_topic("home/+/temp/#",true)&&valid_topic("#",true)&&!valid_topic("a#/",true)&&!valid_topic("a/+b",true)&&!valid_topic("x/#",false)&&!valid_topic("",true),"topic syntax");
    auto c=connect("fixture","u","p");check(c[0]==0x10&&c[9]==0xc2,"connect flags");reject([]{connect("x","","p");},"password requires user");
    check(subscribe(1,"a/#")==Bytes({0x82,8,0,1,0,3,'a','/','#',0}),"subscribe wire");
    check(unsubscribe(42,"a")==Bytes({0xa2,5,0,42,0,1,'a'}),"unsubscribe wire");
    Bytes payload{0,255,13};auto p=publish("a",payload,true);check(p==Bytes({0x31,6,0,1,'a',0,255,13}),"retained binary");
    Reader r;for(auto x:p){r.feed(std::span(&x,1));}auto got=r.next();check(got&&message(*got).payload==payload&&message(*got).retained&&message(*got).topic=="a"&&!r.next(),"fragmented exact packet");
    auto big=publish("x",Bytes(256,1),false);r.feed(std::span(big.data(),2));check(!r.next(),"fragmented length");r.feed(std::span(big.data()+2,big.size()-2));r.feed(Bytes{0xd0,0});check(message(*r.next()).payload.size()==256&&pingresp(*r.next()),"coalesced messages");
    connack({0x20,{0,0}});++count;reject([]{connack({0x20,{0,4}});},"bad auth");reject([]{connack({0x20,{1,0}});},"clean session");
    check(suback({0x90,{0,7,0}})==7&&unsuback({0xb0,{0,7}})==7,"ack IDs");reject([]{suback({0x90,{0,7,128}});},"subscription denied");
    reject([]{message({0x32,{0,1,'x',0,1}});},"QoS1 not negotiated");reject([]{message({0x30,{0,9,'x'}});},"malformed topic");
    reject([]{Reader a;a.feed(Bytes{0x30,0x80,0});a.next();},"overlong length");reject([]{Reader a;a.feed(Bytes{0x30,0xff,0xff,0x7f});a.next();},"body cap");
    check(ping()==Bytes({0xc0,0})&&disconnect()==Bytes({0xe0,0}),"control packets");
    for(unsigned i=0;i<4096;++i){Reader a;Bytes b{0x30,static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),0,1,'t'};try{a.feed(b);if(auto p=a.next()){try{message(*p);}catch(...){}}}catch(...){}}
    std::cout<<count<<" MQTT wire checks + 4096 malformed cases passed\n";
}
