#include "contour/ssh_win.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=4)return 1;
    try{
        const auto port=static_cast<unsigned short>(std::stoi(argv[1]));std::filesystem::path local(argv[2]);std::string expected=argv[3];
        auto require=[](bool v,const char* why){if(!v)throw std::runtime_error(why);};
        auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}require(bad,why);};
        auto observed=SshClient::probe("127.0.0.1",port);
        require(ssh_pin_matches(expected,observed.fingerprint),"observed host fingerprint mismatch");
        auto wrong=expected;wrong[7]=wrong[7]=='A'?'B':'A';
        reject([&]{SshAuth auth;auth.user="fixture-user";auth.secret="owned-password";SshClient::connect("127.0.0.1",port,wrong,std::move(auth));},"wrong pin accepted");
        SshAuth auth;auth.user="fixture-user";auth.secret="owned-password";
        auto client=SshClient::connect("127.0.0.1",port,expected,std::move(auth));
        require(client->connected(),"password auth did not connect");
        auto exec=client->exec("fixture-command");
        require(exec.output.find("owned-output")!=std::string::npos&&exec.output.find("owned-stderr")!=std::string::npos&&exec.exit_status&&*exec.exit_status==7,"native exec result");
        auto list=client->open_files(std::string("/"));
        require(list.root=="/"&&list.entries.size()==2,"native SFTP list");
        auto find=[](const SftpList& list,const std::string& name){for(auto& e:list.entries)if(e.name==name)return e;throw std::runtime_error("missing fixture entry: "+name);};
        auto item=find(list,"a b.txt");require(item.bytes&&*item.bytes==13&&!item.directory,"fixture attributes");
        auto dest=local/"download.txt";require(client->download(item,dest)==13,"native download bytes");
        {std::ifstream in(dest,std::ios::binary);std::string data((std::istreambuf_iterator<char>(in)),{});require(data=="fixture-bytes","native download content");}
        reject([&]{client->download(item,dest);},"overwrite local allowed");require(client->connected(),"safe overwrite refusal disconnected");
        auto upload=local/"new.txt";{std::ofstream out(upload,std::ios::binary);out<<"owned upload";}
        require(client->upload("/",upload)==12,"native upload bytes");
        reject([&]{client->upload("/",upload);},"overwrite remote allowed");require(client->connected(),"safe overwrite refusal disconnected");
        client->mkdir("/","new folder");auto added=find(client->list("/"),"new.txt");client->rename(added,"renamed.txt");
        auto moved=find(client->list("/"),"renamed.txt");client->remove(moved);
        auto empty=find(client->list("/"),"new folder");client->remove(empty);
        require(client->list("/").entries.size()==2,"native final list");
        client.reset();
        SshAuth key_auth;key_auth.user="fixture-user";key_auth.private_key=local/"fixture-rsa.pem";
        auto keyed=SshClient::connect("127.0.0.1",port,expected,std::move(key_auth));
        require(keyed->connected(),"RSA private key auth");
        auto second=keyed->exec("fixture-command");require(second.exit_status&&*second.exit_status==7,"key auth command");
        std::stop_source cancel;cancel.request_stop();reject([&]{keyed->exec("fixture-command",cancel.get_token());},"cancelled command accepted");
        std::cout<<"PASS native SSH pinned host, password/RSA auth, actual exec, SFTP list/get/put/mkdir/rename/delete and no overwrite\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
