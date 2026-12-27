#include "contour/smb_path.hpp"
#include <iostream>
#include <cstdlib>
using namespace contour;
unsigned count=0;
void require(bool ok,const char* name){if(!ok){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}++count;}
template<class F>void reject(F f,const char* why){try{f();}catch(...){++count;return;}require(false,why);}
int main(){
 auto e=smb_endpoint("192.168.1.2","","Media Share","WORKGROUP","user");require(e.port==445&&e.share=="Media Share","explicit share");
 reject([]{smb_endpoint("127.0.0.1","1445","data$","","fixture");},"nonstandard port not validated");
 require(smb_path("").empty()&&smb_join(smb_path("folder/file.txt"))=="folder/file.txt","relative path");
 require(smb_component("Файл.txt")=="Файл.txt","valid UTF8");
 for(auto name:{".","..","folder/child","folder\\child","file:stream","NUL","Con.txt","COM1","LPT9.txt","x. ","x.","name?","x\x01"})reject([&]{smb_component(name);},"unsafe segment");
 reject([]{smb_component("\xc0\x80");},"invalid UTF8");
 for(auto path:{"/x","a//b","a/","a/../b","../a"})reject([&]{smb_path(path);},"unsafe path");
 for(auto host:{"8.8.8.8","host","010.0.0.1","example.onion"})reject([&]{smb_endpoint(host,"","files","","user");},"unsafe SMB host");
 for(auto share:{"IPC$","ADMIN$","C$"})reject([&]{smb_endpoint("127.0.0.1","",share,"","user");},"administrative share");
 reject([]{smb_endpoint("127.0.0.1","","files","","");},"anonymous not allowed");
 std::cout<<count<<" SMB path/share/endpoint checks passed\n";
}
