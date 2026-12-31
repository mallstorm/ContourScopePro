#include "contour/ssh_win.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <atomic>
#include <chrono>
#include <thread>
using namespace contour;
namespace {
void require_scope(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> void reject_scope(F f,const char* why){bool rejected=false;try{f();}catch(...){rejected=true;}require_scope(rejected,why);}
template<class F> void await_scope(F f,const char* why){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!f()&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(std::chrono::milliseconds(20));require_scope(f(),why);}
SshAuth owned_auth(){SshAuth a;a.user="fixture-user";a.secret="owned-password";return a;}
int scoped_fixture(unsigned short port,const std::filesystem::path& local,const std::string& pin){
    auto fresh=[&]{return SshScopeLease::loopback_fixture(port,[]{return true;});};
    auto receipt=[&](const std::shared_ptr<SshScopeLease>& lease){auto r=lease->receipt();require_scope(r&&r->source=="127.0.0.1"&&r->peer=="127.0.0.1"&&r->port==port&&r->source_port&&r->interface_index,"actual exact bound local/peer/port or ifindex missing");return *r;};
    auto closed=[&](const SshScopedReceipt& r){await_scope([&]{return std::filesystem::exists(local/("closed-"+std::to_string(r.source_port)));},"exact server-side connection_lost receipt missing");};
    std::stop_source operation;
    auto probe=fresh();auto observed=SshClient::probe_scoped(probe,operation.get_token());require_scope(ssh_pin_matches(pin,observed.fingerprint)&&probe->revoked(),"scoped probe key/terminal");closed(receipt(probe));
    reject_scope([&]{SshClient::probe_scoped(probe,operation.get_token());},"scoped probe reuse accepted");
    auto wrong=fresh();auto bad_pin=pin;bad_pin[7]=bad_pin[7]=='A'?'B':'A';unsigned releases=0;
    reject_scope([&]{SshClient::connect_scoped(wrong,bad_pin,[&]{++releases;return owned_auth();},operation.get_token());},"scoped wrong pin accepted");
    require_scope(releases==0&&wrong->revoked(),"credential provider invoked before exact key verification");closed(receipt(wrong));
    auto invalid=SshScopeLease::loopback_fixture(port,[]{return false;});
    reject_scope([&]{SshClient::probe_scoped(invalid,operation.get_token());},"revoked owner opened socket");require_scope(!invalid->receipt(),"invalid owner got socket receipt");
    LanScope wrong_scope{"owned wrong scope","192.168.188.13",24,1};wrong_scope.guid="{fixture}";wrong_scope.hardware=true;
    reject_scope([&]{auto l=SshScopeLease::for_lan(wrong_scope,"127.0.0.1",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});(void)SshClient::probe_scoped(l,operation.get_token());},"foreign production peer accepted");
    auto physical=SshScopeLease::for_lan(wrong_scope,"192.168.188.22",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});
    reject_scope([&]{SshClient::probe_scoped(physical,operation.get_token());},"nonexistent physical scope connected");require_scope(!physical->receipt(),"wrong physical scope got socket receipt");
    std::stop_source stopped;stopped.request_stop();auto cancelled=fresh();reject_scope([&]{SshClient::probe_scoped(cancelled,stopped.get_token());},"cancelled preflight connected");require_scope(!cancelled->receipt(),"cancelled got socket receipt");
    // Native release provider is reached only after the actual same-socket key pin.
    // Revoke while that provider is gated, then let it return; no auth may be sent.
    auto preauth=fresh();std::atomic_bool entered=false,release=false,rejected=false,success=false;
    std::jthread pending([&]{try{auto c=SshClient::connect_scoped(preauth,pin,[&]{
        entered=true;await_scope([&]{return release.load();},"credential provider gate timeout");return owned_auth();
    },operation.get_token());success=c&&c->connected();}catch(...){rejected=true;}});
    try{await_scope([&]{return entered.load();},"same-socket preauth provider not reached");}catch(...){preauth->revoke();release=true;throw;}const auto pr=receipt(preauth);preauth->revoke();release=true;pending.join();
    require_scope(rejected&&!success&&preauth->revoked(),"revocation after host-key but before userauth failed");closed(pr);
    auto idle=fresh();auto client=SshClient::connect_scoped(idle,pin,owned_auth,operation.get_token());const auto ir=receipt(idle);
    require_scope(client->connected()&&ssh_pin_matches(client->key().fingerprint,pin),"scoped positive auth");
    auto listing=client->open_files(std::string("/"),operation.get_token());require_scope(listing.entries.size()==2,"scoped actual SFTP list");
    auto cmd=client->exec("fixture-command",operation.get_token());require_scope(cmd.exit_status&&*cmd.exit_status==7&&cmd.output.find("owned-output")!=std::string::npos,"scoped actual SSH output");
    reject_scope([&]{SshClient::probe_scoped(idle,operation.get_token());},"live scoped lease reuse accepted");reject_scope([&]{SshClient::probe_scoped(idle,stopped.get_token());},"live scoped lease reuse with cancelled caller accepted");require_scope(client->connected()&&!idle->revoked(),"rejected duplicate disrupted owned session");
    idle->revoke();require_scope(!client->connected(),"idle revocation not immediately visible");closed(ir);
    reject_scope([&]{client->exec("fixture-command",operation.get_token());},"revoked idle command allowed");reject_scope([&]{client->list("/",operation.get_token());},"revoked idle SFTP allowed");client.reset();
    std::atomic_bool active_owner=true;auto active=SshScopeLease::loopback_fixture(port,[&]{return active_owner.load();});auto busy=SshClient::connect_scoped(active,pin,owned_auth,operation.get_token());const auto ar=receipt(active);std::atomic_bool in_flight_rejected=false,in_flight_success=false;
    std::jthread inflight([&]{try{(void)busy->exec("fixture-held-command",operation.get_token());in_flight_success=true;}catch(...){in_flight_rejected=true;}});
    try{await_scope([&]{return std::filesystem::exists(local/"held-command-started");},"owned command never reached server");}catch(...){active->revoke();throw;}
    active_owner=false;try{closed(ar);}catch(...){active->revoke();throw;}active_owner=true;inflight.join();require_scope(in_flight_rejected&&!in_flight_success&&!busy->connected(),"in-flight owner drift did not stop exact operation");
    reject_scope([&]{busy->exec("fixture-command",operation.get_token());},"revoked in-flight lease reused");busy.reset();
    std::cout<<"PASS scoped SSH: exact bound local/peer/port/interface, wrong pin zero credential release, gated same-socket preauth revoke, idle and actual in-flight revoke exact server close, no reuse; actual SFTP list and command\n";return 0;
}
int rekey_fixture(unsigned short port,const std::filesystem::path& local,const std::string& pin){
    auto lease=SshScopeLease::loopback_fixture(port,[]{return true;});std::stop_source operation;
    auto c=SshClient::connect_scoped(lease,pin,owned_auth,operation.get_token());auto receipt=lease->receipt();
    require_scope(receipt&&receipt->source=="127.0.0.1"&&receipt->peer=="127.0.0.1"&&receipt->port==port&&receipt->source_port,"rekey exact owned peer");
    auto result=c->exec("fixture-rekey-command",operation.get_token());std::string expected;for(unsigned i=0;i<2048;++i)expected+="0123456789ABCDEF";
    require_scope(result.exit_status&&*result.exit_status==0&&result.output==expected&&c->connected()&&!lease->revoked()&&ssh_pin_matches(pin,c->key().fingerprint),"actual same pinned SSH rekey output/session");
    auto list=c->open_files(std::string("/"),operation.get_token());require_scope(list.entries.size()==2&&c->connected(),"actual same session SFTP after rekey");
    lease->revoke();await_scope([&]{return std::filesystem::exists(local/("closed-"+std::to_string(receipt->source_port)));},"exact rekey server peer close missing");
    require_scope(!c->connected(),"rekey scoped revoke not visible");
    std::cout<<"PASS actual scoped same-pin 32768-byte output and subsequent SFTP on same exact owned connection\n";return 0;
}
}
int main(int argc,char** argv){
    if(argc==5&&std::string(argv[1])=="rekey"){
        try{return rekey_fixture(static_cast<unsigned short>(std::stoi(argv[2])),argv[3],argv[4]);}catch(const std::exception& e){std::cerr<<"Scoped SSH rekey fixture: "<<e.what()<<"\n";return 1;}
    }
    if(argc==5&&std::string(argv[1])=="scoped"){
        try{return scoped_fixture(static_cast<unsigned short>(std::stoi(argv[2])),argv[3],argv[4]);}catch(const std::exception& e){std::cerr<<"Scoped SSH fixture: "<<e.what()<<"\n";return 1;}
    }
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
