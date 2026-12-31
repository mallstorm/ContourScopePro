#include "contour/snmp.hpp"
#include "contour/lan_win.hpp"
#include <iostream>
#include <stdexcept>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
using namespace contour;
using namespace std::chrono_literals;
namespace {
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
bool wait_until(const std::function<bool()>& predicate){auto end=std::chrono::steady_clock::now()+3s;while(std::chrono::steady_clock::now()<end){if(predicate())return true;std::this_thread::sleep_for(10ms);}return predicate();}
}
int main(int argc,char** argv){try{
 if(argc!=3)return 1;auto port=static_cast<unsigned short>(std::stoi(argv[1]));auto dir=std::filesystem::path(argv[2]);
 const auto exact=snmp_oid("1.3.6.1.2.1.1.1.0"),root=snmp_oid("1.3.6.1.2.1.1");
 auto get=snmp_read("127.0.0.1",port,"owned-read",exact,false,{});
 if(!get.complete||get.rows.size()!=1||get.rows[0].value!="owned")throw std::runtime_error(get.note);
 auto walk=snmp_read("127.0.0.1",port,"owned-read",root,true,{});
 if(!walk.complete||walk.rows.size()!=2||walk.rows[1].value!="42")throw std::runtime_error(walk.note);
 std::stop_source stop;stop.request_stop();auto cancel=snmp_read("127.0.0.1",port,"owned-read",root,true,stop.get_token());if(!cancel.cancelled)throw std::runtime_error("cancel");
 std::cout<<"PASS actual loopback SNMP GET, GETNEXT, branch and cancel\n";

 // Optional actual second loopback address, otherwise an existing local
 // host interface for a foreign-source datagram directed only to localhost.
 {std::ofstream local(dir/"local-source.txt");for(const auto& row:local_lan_scopes())if(row.hardware&&row.source!="127.0.0.1"){local<<row.source;break;}}
 auto fixture=[&]{return SnmpScopeLease::loopback_fixture(port,[]{return true;});};
 unsigned calls=0;auto provider=[&]{++calls;return std::string("unexpected");};
 auto pre=fixture();pre->revoke();require(pre->read(provider,exact,false,{}).cancelled&&!pre->receipt()&&calls==0,"pre-revoked");
 auto stopped=fixture();require(stopped->read(provider,exact,false,stop.get_token()).cancelled&&!stopped->receipt()&&calls==0,"pre-stop");
 auto bad_owner=SnmpScopeLease::loopback_fixture(port,[]{return false;});require(bad_owner->read(provider,exact,false,{}).cancelled&&!bad_owner->receipt()&&calls==0,"wrong owner");
 bool denied=false;LanScope wrong{"owned wrong scope","192.168.188.13",24,1};wrong.guid="{fixture}";wrong.hardware=true;
 try{(void)SnmpScopeLease::for_lan(wrong,"127.0.0.1",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});}catch(...){denied=true;}require(denied,"foreign physical scope accepted");
 // Valid-looking private peer, deliberately nonexistent physical GUID/digests.
 // Provider itself never supplies credentials even on a regression, so no UDP
 // packet can be sent to a non-fixture endpoint.
 auto wrong_phys=SnmpScopeLease::for_lan(wrong,"192.168.188.22",port,std::string(64,'a'),std::string(64,'b'),[]{return true;});
 unsigned wrong_calls=0;auto wrong_result=wrong_phys->read([&]()->std::string{++wrong_calls;throw std::runtime_error("no fixture community");},exact,false,{});
 require(wrong_result.cancelled&&!wrong_phys->receipt()&&wrong_calls==0,"wrong physical scope reached socket/provider");

 auto missing=fixture();require(!missing->read({},exact,false,{}).complete&&!missing->receipt(),"missing provider reached socket");
 auto empty=fixture();unsigned empty_calls=0;auto empty_result=empty->read([&]{++empty_calls;return std::string{};},exact,false,{});require(!empty_result.complete&&!empty_result.cancelled&&empty_result.rows.empty()&&empty_calls==1&&empty->receipt(),"empty community not refused");

 auto no_wire=fixture();std::atomic_bool entered=false,release=false;SnmpScan waiting;std::stop_source active_stop;
 std::jthread gated([&]{waiting=no_wire->read([&]{entered=true;if(!wait_until([&]{return release.load();}))throw std::runtime_error("fixture provider release");return std::string("unexpected");},exact,false,active_stop.get_token());});
 const bool started=wait_until([&]{return entered.load();});auto observed=no_wire->receipt();
 const auto duplicate=no_wire->read(provider,exact,false,{});const bool retained=!no_wire->revoked();
 no_wire->revoke();release=true;gated.join();
 require(started&&observed&&observed->source=="127.0.0.1"&&observed->peer=="127.0.0.1"&&observed->port==port&&observed->source_port&&observed->interface_index&&!duplicate.complete&&retained&&calls==0&&waiting.cancelled&&waiting.rows.empty()&&no_wire->revoked(),"gated provider, exact socket proof, duplicate and revoke");
 std::cout<<"PASS scoped SNMP preflight zero, wrong owner/scope, missing provider, gated exact socket release/duplicate/revoke without wire\n";
 auto operation=[&](const char* key,const SnmpOid& oid,bool next){
    auto lease=fixture();unsigned count=0;auto result=lease->read([&]{++count;return std::string(key);},oid,next,{});
    auto receipt=lease->receipt();require(receipt&&receipt->source=="127.0.0.1"&&receipt->peer=="127.0.0.1"&&receipt->port==port&&receipt->source_port&&receipt->interface_index&&count==1,"scoped actual receipt/provider count");
    {std::ofstream file(dir/(std::string(key)+".port"));file<<receipt->source_port;}
    auto again=lease->read(provider,oid,next,{});require(!again.complete&&again.rows.empty()&&calls==0,"single use");
    return result;
 };
 auto g=operation("scope-get",exact,false);require(g.complete&&g.rows.size()==1&&g.rows[0].value=="owned-scoped","actual strict GET; foreign peer datagrams not accepted");
 auto w=operation("scope-walk",root,true);require(w.complete&&w.rows.size()==2&&w.rows[1].value=="42","actual strict walk/branch");
 auto e=operation("scope-exception",exact,false);require(e.complete&&e.rows.size()==1&&e.rows[0].end&&e.rows[0].type=="noSuchInstance","exact GET exception");
 auto end=operation("scope-end",root,true);require(end.complete&&end.rows.empty(),"exact GETNEXT end");
 for(auto key:{"scope-id","scope-community","scope-trunc","scope-wrong-oid","scope-exception-oid","scope-unknown","scope-large","scope-get-end","scope-get-null"}){
    auto r=operation(key,exact,false);require(!r.complete&&!r.capped&&!r.cancelled&&r.rows.empty(),key);
 }
 for(auto key:{"scope-duplicate","scope-decreasing","scope-next-nosuch","scope-next-end-oid","scope-next-null"}){
    auto r=operation(key,root,true);require(!r.complete&&!r.capped&&!r.cancelled&&r.rows.empty(),key);
 }
 auto cap=operation("scope-cap",root,true);require(!cap.complete&&cap.capped&&!cap.cancelled&&cap.rows.size()==64,"actual 64 cap incomplete");
 std::atomic_bool owner=true;auto inflight=SnmpScopeLease::loopback_fixture(port,[&]{return owner.load();});SnmpScan pending;std::stop_source in_flight_stop;
 std::jthread runner([&]{pending=inflight->read([]{return std::string("scope-inflight");},root,true,in_flight_stop.get_token());});
 const bool received=wait_until([&]{return std::filesystem::exists(dir/"inflight-received");});
 owner=false;const bool revoked=wait_until([&]{return inflight->revoked();});
 {std::ofstream release_wire(dir/"inflight-release");release_wire<<"release";}
 runner.join();owner=true;auto r=inflight->receipt();
 require(received&&revoked&&r&&pending.cancelled&&!pending.complete&&pending.rows.empty()&&!pending.capped&&inflight->revoked(),"actual owner drift after first result and pending next clears rows, sticky A-B-A");
 {std::ofstream file(dir/"scope-inflight.port");file<<r->source_port;}
 require(inflight->read(provider,root,true,{}).rows.empty()&&calls==0,"revoked reuse");
 auto token_lease=fixture();SnmpScan token_pending;std::stop_source token_cancel;
 std::jthread token_runner([&]{token_pending=token_lease->read([]{return std::string("scope-token-stop");},root,true,token_cancel.get_token());});
 const bool token_received=wait_until([&]{return std::filesystem::exists(dir/"token-received");});
 token_cancel.request_stop();const bool token_revoked=token_lease->revoked();
 {std::ofstream release_wire(dir/"token-release");release_wire<<"release";}
 token_runner.join();auto token_receipt=token_lease->receipt();
 require(token_received&&token_revoked&&token_receipt&&token_pending.cancelled&&!token_pending.complete&&token_pending.rows.empty()&&!token_pending.capped,"actual stop-token revokes exact pending socket and clears prior rows");
 {std::ofstream file(dir/"scope-token-stop.port");file<<token_receipt->source_port;}
 std::cout<<"PASS scoped SNMP exact bound GET/WALK, legal exceptions, foreign source/port receipt, malformed/id/community/OID/type/size/monotone denial, 64 cap incomplete, inflight owner revoke all rows cleared\n";
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
