#include "contour/ftp_win.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
 if(argc!=5)return 1;auto port=static_cast<unsigned short>(std::stoi(argv[1]));std::filesystem::path local(argv[2]);std::string mode=argv[3],action=argv[4];
 auto security=mode=="plain"?FtpSecurity::plain:mode=="explicit"?FtpSecurity::explicit_tls:FtpSecurity::implicit_tls;
 FtpClient client(security,"127.0.0.1",port,"fixture-user","owned-password","/");
 auto require=[](bool x,const char* why){if(!x)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}require(bad,why);};
 reject([&]{FtpClient bad(FtpSecurity::plain,"010.0.0.1",port,"u","p","/");},"ambiguous IPv4 accepted");
 reject([&]{FtpClient bad(FtpSecurity::implicit_tls,"fixture.onion.",port,"u","p","/");},"hidden address accepted");
 if(action=="reject"){reject([&]{client.list("/");},"untrusted FTPS accepted");std::cout<<"PASS untrusted FTPS refused\n";return 0;}
 auto list=client.list("/");require(list.mlsd&&list.entries.size()==2&&!list.ambiguous,"MLSD native");
 auto find=[](const FtpListing& list,const std::string& name){for(auto& e:list.entries)if(e.name==name)return e;throw std::runtime_error("Missing fixture file "+name);};
 auto item=find(list,"a b.txt");require(item.bytes&&*item.bytes==15&&!item.directory,"fixture attributes");
 auto empty=client.list("/folder");require(empty.mlsd&&empty.entries.empty(),"folder navigation");
 auto dest=local/"download.txt";require(client.download(item,dest)==15,"download bytes");
 {std::ifstream in(dest,std::ios::binary);std::string data((std::istreambuf_iterator<char>(in)),{});require(data=="owned ftp bytes","exact content");}
 reject([&]{client.download(item,dest);},"local overwrite allowed");
 auto file=local/"new.txt";{std::ofstream out(file,std::ios::binary);out<<"owned upload";}
 require(client.upload("/",file)==12,"upload bytes");reject([&]{client.upload("/",file);},"remote overwrite allowed");
 client.mkdir("/","new folder");auto added=find(client.list("/"),"new.txt");client.rename(added,"renamed.txt");
 client.remove(find(client.list("/"),"renamed.txt"));client.remove(find(client.list("/"),"new folder"));
 require(client.list("/").entries.size()==2,"final listing");
 std::cout<<"PASS native "<<mode<<" FTP list/get/put/mkdir/rename/delete and no existing file overwrite\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
