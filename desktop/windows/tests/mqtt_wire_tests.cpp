#include "contour/mqtt_wire.hpp"
#include "contour/mqtt_live_ticket.hpp"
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
    check(filter_matches("sport/#","sport")&&filter_matches("sport/#","sport/")&&filter_matches("sport/+","sport/")&&!filter_matches("sport/+","sport")&&filter_matches("+/+","/")&&!filter_matches("#","$SYS/status")&&!filter_matches("+/#","$SYS/status")&&filter_matches("$SYS/#","$SYS/status")&&!filter_matches("a/#","ab/x")&&filter_matches("a/+/x","a//x")&&!filter_matches("a/+/x","a/xx/x/y"),"scoped exact levels and $");
    check(scoped_connect("c",false,"","")==connect("c","","")&&scoped_connect("c",true,"u","p")==connect("c","u","p"),"scoped clean session exact");
    auto empty_password=scoped_connect("c",true,"u","");check(empty_password[9]==0xc2&&empty_password[empty_password.size()-1]==0&&empty_password[empty_password.size()-2]==0,"explicit zero-length password flag");
    reject([]{scoped_connect("c",false,"u","");},"none with credentials");reject([]{scoped_connect("c",true,"","");},"credential mode needs user");
    check(scoped_subscribe(1,"a/#")==subscribe(1,"a/#")&&scoped_unsubscribe(1,"a/#")==unsubscribe(1,"a/#")&&scoped_publish("a",payload,false)==publish("a",payload,false),"scoped explicit packets");
    reject([]{scoped_publish("a",Bytes(65537,1),false);},"scoped payload cap");reject([]{scoped_subscribe(1,std::string(513,'a'));},"scoped filter cap");
    Reader sensitive(true);sensitive.feed(Bytes{0x30,5,0,1,'t','a','b',0xd0,0});auto sp=sensitive.next();check(sp&&scoped_message(*sp).topic=="t"&&scoped_message(*sp).payload==Bytes({'a','b'})&&pingresp(*sensitive.next())&&!sensitive.next(),"sensitive reader coalesced exact");sensitive.feed(Bytes{0x30,0x80});sensitive.clear();check(!sensitive.next(),"sensitive partial clear");
    reject([]{Reader a(true);a.feed(Bytes(max_body+5+65537,1));},"sensitive cumulative Reader bound");
    reject([]{scoped_message({0x38,{0,1,'x'}});},"scoped DUP QoS0 rejected");reject([]{scoped_message({0x30,{0,1,0}});},"scoped malformed topic");
    for(unsigned i=0;i<4096;++i){Reader a(true);Bytes b{0x30,static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),0,1,'t'};try{a.feed(b);if(auto p=a.next()){try{auto m=scoped_message(*p);clear(m);}catch(...){}clear(p->body);}}catch(...){ }a.clear();}
    check(scoped_preview("hello")=="hello"&&scoped_preview("\xd0\xa2")=="\xd0\xa2","safe text");
    check(scoped_preview(std::string("\x00\xff",2))=="HEX \\x00\\xFF"&&scoped_preview("x\xe2\x80\xae")=="x\\xE2\\x80\\xAE","binary/bidi escaped");
    check(scoped_preview(std::string(513,'a'))==std::string(512,'a')+" … (513 bytes)"&&scoped_preview("abcdef",3)=="abc … (6 bytes)","preview limit");
    check(scoped_preview("\xd0\xa2",1)=="HEX \\xD0 … (2 bytes)","partial utf8 escaped");
    using namespace contour;
    for(unsigned flags=0;flags<32;++flags){auto b=[&](unsigned i){return (flags&(1u<<i))!=0;};check(mqtt_live_native_current(b(0),b(1),b(2),b(3),b(4))==(!b(0)||flags==23),"live client gate");}
    for(unsigned flags=0;flags<256;++flags){auto b=[&](unsigned i){return (flags&(1u<<i))!=0;};check(mqtt_live_send_allowed(b(0),b(1),b(2),b(3),b(4),b(5),b(6),b(7))==(flags==223),"live consent gate");}
    for(unsigned flags=0;flags<32;++flags){auto b=[&](unsigned i){return (flags&(1u<<i))!=0;};check(mqtt_live_control_matches(b(0),b(1),b(2),b(3),b(4))==(flags==31),"live control gate");}
    for(std::uint64_t submitted=0;submitted<4;++submitted)for(std::uint64_t observed=0;observed<4;++observed)check(mqtt_live_serial_matches(submitted,observed)==(submitted==observed),"exact operation receipt");
    MqttLiveTicket ticket(180000);check(ticket.can_probe(1)&&ticket.begin_auth(1)&&!ticket.begin_auth(2)&&ticket.finish_auth(2)&&ticket.valid(180001),"one use exact startup");ticket.revoke();check(!ticket.valid(2)&&!ticket.finish_auth(2),"sticky revoke");
    std::cout<<count<<" MQTT wire checks + 4096 malformed cases per mode passed\n";
}
