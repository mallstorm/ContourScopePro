#include "contour/telnet_wire.hpp"
#include "contour/console_live_ticket.hpp"
#include <iostream>
#include <cstdlib>
#include <stdexcept>
using namespace contour::telnet;
void check(bool v){if(!v){std::cerr<<"Telnet wire failure\n";std::exit(1);}}
int main(){
 Decoder d;auto x=d.feed(Bytes{'h','i',13});check(x.text==Bytes({'h','i',10}));
 x=d.feed(Bytes{10,255});check(x.text.empty()&&x.replies.empty());
 x=d.feed(Bytes{251});check(x.text.empty()&&x.replies.empty());
 x=d.feed(Bytes{1,255,253,31,'x'});check(x.text==Bytes({'x'})&&x.replies==Bytes({255,254,1,255,252,31}));
 x=d.feed(Bytes{255,252,1,255,254,31,255,255});check(x.text==Bytes({255})&&x.replies.empty());
 x=d.feed(Bytes{255,250,24,1,255});check(x.text.empty());
 x=d.feed(Bytes{255,4,255,240,'a',13});check(x.text==Bytes({'a',10}));
 x=d.feed(Bytes{0,'b'});check(x.text==Bytes({'b'}));check(line("hello")==Bytes({'h','e','l','l','o',13,10}));
 try{line("x\ny");return 1;}catch(const std::runtime_error&){}
 try{Decoder t;t.feed(Bytes{255,250});t.feed(Bytes(8193,1));return 1;}catch(const std::runtime_error&){}
 for(unsigned i=0;i<4096;++i){Decoder t;try{t.feed(Bytes{255,static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),255,250});}catch(...){}}
 TerminalText text;check(text.feed(Bytes{0x1b,'[','3','1'})=="");
 check(text.feed(Bytes{'m','o','k',0x1b,']','0',';','x',7,'!'})=="ok!");
 check(text.feed(Bytes{0xd0})=="");check(text.feed(Bytes{0xa2})=="\xd0\xa2");
 check(text.feed(Bytes{0xff,0,9})=="\\xFF\\x00\t");
 check(text.feed(Bytes{0xe2,0x80,0xae})=="\\xE2\\x80\\xAE");
 check(text.feed(Bytes{0xf0})==""&&text.finish()=="\\xF0");
 check(text.feed(Bytes{13})=="\n"&&text.feed(Bytes{10,'x'})=="x");
 Decoder scoped;check(scoped.feed(Bytes{255,251},true).replies.empty());scoped.clear();
 check(scoped.feed(Bytes{1,'x'},true).replies.empty());
 TerminalText scoped_text;check(scoped_text.feed(Bytes{0xc3},true).empty());scoped_text.clear();
 check(scoped_text.feed(Bytes{0xa9},true)=="\\xA9");
 check(scoped_text.feed(Bytes{0x1b,'[','3'},true).empty());scoped_text.clear();
 check(scoped_text.feed(Bytes{'m','x'},true)=="mx");
 check(line(std::string(4096,static_cast<char>(255))).size()==8194);
 try{line(std::string(4097,'x'));return 1;}catch(const std::runtime_error&){}
 for(unsigned i=0;i<4096;++i){Decoder sensitive;try{sensitive.feed(Bytes{255,static_cast<std::uint8_t>(i),static_cast<std::uint8_t>(i>>4),255,250},true);}catch(...){}sensitive.clear();}
 using namespace contour;
 ConsoleLiveTicket ticket(100);check(ticket.can_probe(100)&&!ticket.can_probe(101)&&ticket.begin_auth(100)&&!ticket.begin_auth(100)&&ticket.finish_auth(100)&&ticket.authenticated()&&ticket.valid(101));ticket.revoke();check(!ticket.valid(1)&&!ticket.finish_auth(1));
 for(unsigned flags=0;flags<32;++flags){auto bit=[&](unsigned i){return (flags&(1u<<i))!=0;};check(console_live_native_current(bit(0),bit(1),bit(2),bit(3),bit(4))==(!bit(0)||flags==23));}
 for(unsigned flags=0;flags<256;++flags){auto bit=[&](unsigned i){return (flags&(1u<<i))!=0;};check(console_live_send_allowed(bit(0),bit(1),bit(2),bit(3),bit(4),bit(5),bit(6),bit(7))==(flags==223));}
 for(unsigned flags=0;flags<32;++flags){auto bit=[&](unsigned i){return (flags&(1u<<i))!=0;};check(console_live_control_matches(bit(0),bit(1),bit(2),bit(3),bit(4))==(flags==31));}
 std::cout<<"PASS 322 selected-console startup/native-generation/consent/pending/HWND predicates\n";
 std::cout<<"Telnet 27 wire/display checks +4096 malformed cases per mode passed\n";
}
