#include "contour/ssh_safety.hpp"
#include "contour/ssh_live_ticket.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){unsigned n=0;try{
 auto need=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool threw=false;try{fn();}catch(...){threw=true;}need(threw,why);};
 std::array<std::uint8_t,32> digest{};for(unsigned i=0;i<32;++i)digest[i]=i;
 auto changed=digest;changed[31]^=1;need(ssh_scoped_hash_matches(digest,digest)&&!ssh_scoped_hash_matches(digest,changed)&&!ssh_scoped_hash_matches(digest,{})&&!ssh_scoped_hash_matches({},digest)&&!ssh_scoped_hash_matches(digest,std::span<const std::uint8_t>(digest.data(),31)),"scoped rekey exact raw32; changed/missing/truncated denied");
 for(unsigned bits=0;bits<16;++bits)need(ssh_live_preserve_draft(bits&1,bits&2,bits&4,bits&8)==(bits==7),"draft only same current visible context with no operation");
 for(unsigned bits=0;bits<32;++bits)need(ssh_live_native_current(bits&1,bits&2,bits&4,bits&8,bits&16)==(!(bits&1)||bits==23),"confirmed session must have live native client and lease; preauth may not");
 SshLiveTicket a(180000),b(180000),expired(1);
 need(a.can_probe(179999)&&!a.can_probe(180001)&&!expired.begin_auth(0),"declaration expiry");
 need(a.begin_auth(180000)&&!a.begin_auth(180000)&&!a.can_probe(180000),"one consumed auth start");
 need(a.finish_auth(180000)&&a.authenticated()&&a.valid(180001)&&!a.begin_auth(180001),"active session beyond declaration deadline; no reconnect");
 a.revoke();need(!a.valid(0)&&!a.finish_auth(0)&&!a.begin_auth(0)&&b.can_probe(0),"sticky exact revocation, unrelated ticket unchanged");
 need(b.begin_auth(1),"new ticket");b.revoke();need(!b.finish_auth(2)&&!b.valid(2),"late successful result denied after cancel");
 SshLiveTicket late(100);need(late.begin_auth(99)&&!late.finish_auth(101)&&!late.valid(101),"expiry during authentication");
 auto pin=ssh_fingerprint(digest);need(pin=="SHA256:AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8","OpenSSH SHA256 exactly");need(ssh_pin_valid(pin)&&ssh_pin_matches(pin,pin),"pin match");auto diff=pin;diff[8]='B';need(!ssh_pin_matches(diff,pin),"pin mismatch");diff=pin;diff.back()='9';need(!ssh_pin_valid(diff),"noncanonical Base64");need(!ssh_pin_valid(pin+"="),"no padding");
 need(ssh_path("/home/test/")=="/home/test"&&ssh_child("/","hello") == "/hello","canonical path");need(ssh_child("/home","Ева.txt")=="/home/Ева.txt","Unicode path");
 for(auto bad:{"relative","/a/../x","/a//b","/a/./b","/a/\\x","/a/\t"})reject([&]{ssh_path(bad);},"unsafe path");
 need(!ssh_safe_name("..")&&!ssh_safe_name("x/y")&&!ssh_safe_name(std::string("a\0b",3)),"component traversal/control");
 need(!ssh_safe_name("\xE2\x80\xAE"),"bidirectional control rejected");
 need(ssh_under_root("/a","/a/b")&&!ssh_under_root("/a","/ab/c"),"component root");
 need(ssh_parent("/a","/a")=="/a"&&ssh_parent("/a","/a/b")=="/a","parent stays in scope");reject([]{ssh_parent("/a","/b/c");},"outside parent");
 need(ssh_display_text("Ева\n")=="Ева\n"&&ssh_display_text("\x1b[31m")=="\\x1B[31m","display no active ESC");
 need(ssh_display_text("\xff")=="\\xFF"&&ssh_display_text("abc",2)=="ab","binary and cap");
 std::cout<<n<<" SSH fingerprint and path checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
