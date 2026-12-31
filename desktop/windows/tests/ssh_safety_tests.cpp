#include "contour/ssh_safety.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){unsigned n=0;try{
 auto need=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool threw=false;try{fn();}catch(...){threw=true;}need(threw,why);};
 std::array<std::uint8_t,32> digest{};for(unsigned i=0;i<32;++i)digest[i]=i;
 auto changed=digest;changed[31]^=1;need(ssh_scoped_hash_matches(digest,digest)&&!ssh_scoped_hash_matches(digest,changed)&&!ssh_scoped_hash_matches(digest,{})&&!ssh_scoped_hash_matches({},digest)&&!ssh_scoped_hash_matches(digest,std::span<const std::uint8_t>(digest.data(),31)),"scoped rekey exact raw32; changed/missing/truncated denied");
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
