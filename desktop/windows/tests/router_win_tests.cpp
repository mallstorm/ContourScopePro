#include "contour/router_win.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
 if(argc!=3&&argc!=4)return 2;auto port=std::stoi(argv[1]);if(port<1||port>65535)return 2;
 const std::string mode=argv[2],user="fixture-user",password="fixture-password",token="1234567890abcdef1234567890abcdef";
 auto kind=mode=="openwrt"||mode=="openwrt-fallback"||mode=="wrong-id"||mode.starts_with("pinned-openwrt-")?RouterKind::openwrt:RouterKind::routeros;
 auto endpoint=router_endpoint(kind,"https://127.0.0.1:"+std::to_string(port));
 std::stop_source stop;if(mode=="cancel")stop.request_stop();std::string pem;if(argc==4)pem=read_router_ca_file(std::filesystem::path(argv[3]));auto approved=observe_router_scope(endpoint);if(approved.raw_key.empty()||!approved.loopback)throw std::runtime_error("Actual owned loopback approval observation absent");
 if(mode=="approval-drift")approved.raw_key+="-different";
 std::optional<RouterPinnedIdentity> pinned;
 if(mode.starts_with("pinned-")){pinned=prepare_router_identity(endpoint,pem,approved);std::cout<<"PREPARED-LEAF "<<pinned->leaf_sha256<<"\nPREPARED-SPKI "<<pinned->spki_pin<<"\n";
    if(mode=="pinned-network")pinned->scope.network_digest=std::string(64,'a');else if(mode=="pinned-identity")pinned->origin="https://127.0.0.1:1";else if(mode=="pinned-trust")pinned->trust="system";
 }
 auto r=diagnose_router(endpoint,user,password,stop.get_token(),mode=="compare-trust"?std::string{}:pem,approved,[&]{return mode!="approval-epoch";},pinned);
 auto has=[&](const std::string& v){return std::any_of(r.facts.begin(),r.facts.end(),[&](const auto& f){return f.detail.find(v)!=std::string::npos;});};
 if(has(user)||has(password)||has(token))throw std::runtime_error("credential/token escaped projection");
 if(mode=="routeros"||mode=="custom-ca"||mode=="custom-chain"||mode=="compare"||mode=="compare-trust"||mode=="pinned-good"){if(r.state!=TaskState::completed||r.result!="router_read"||!has("Owned RouterOS")||!has("AA:BB:CC:DD:EE:FF")){for(const auto& fact:r.facts)std::cerr<<fact.stage<<" : "<<fact.state<<" : "<<fact.detail<<"\n";throw std::runtime_error("RouterOS native HTTPS observation missing");}}
 else if(mode=="partial"){if(r.state!=TaskState::completed||r.result!="router_partial"||!has("Owned RouterOS"))throw std::runtime_error("Read-only ACL must produce partial snapshot");}
 else if(mode=="openwrt"||mode=="openwrt-fallback"||mode=="pinned-openwrt-good"){if(r.state!=TaskState::completed||r.result!="router_read"||!has("Owned OpenWrt")||!has(mode=="openwrt-fallback"?"odhcpd":"LuCI"))throw std::runtime_error("OpenWrt native HTTPS observation missing");}
 else if(mode=="cancel"){if(r.state!=TaskState::cancelled)throw std::runtime_error("Cancellation not observed");}
 else if(r.state!=TaskState::failed)throw std::runtime_error("Router failure incorrectly accepted");if(mode.starts_with("pinned-")&&mode!="pinned-good"&&mode!="pinned-openwrt-good"&&!has("не подтвержд")&&!has("изменился"))throw std::runtime_error("Saved identity failure lacks explicit proof");if(mode=="missing-crl"){for(const auto& fact:r.facts)std::cout<<"NO-CDP "<<fact.stage<<" : "<<fact.state<<" : "<<fact.detail<<"\n";}
 auto leaf_of=[](const Report& report){for(const auto& fact:report.facts)if(fact.stage=="TLS leaf SHA-256"&&fact.state=="observed")return fact.detail;return std::string{};};
 if(r.result=="router_read"||r.result=="router_partial"){auto scope=router_snapshot_scope(r);if(!scope||!has("локальный контроль")&&!has("Локальный контроль"))throw std::runtime_error("Owned actual loopback scope receipt missing");if(leaf_of(r).size()!=64)throw std::runtime_error("Actual verified leaf SHA absent");std::cout<<"VERIFIED-LEAF "<<leaf_of(r)<<"\n";if(mode=="partial"){auto copy=r;r.id=1;copy.id=2;if(router_reports_comparable(r,copy))throw std::runtime_error("Partial scope comparable");}}
 if(mode=="compare"||mode=="compare-trust"){auto next=diagnose_router(endpoint,user,password,{},pem,observe_router_scope(endpoint),[]{return true;});if(next.result!="router_read"||!router_snapshot_scope(next)||leaf_of(next)!=leaf_of(r))throw std::runtime_error("Second actual HTTPS router read missing");r.id=1;next.id=2;if(mode=="compare"){if(!router_reports_comparable(r,next)||compare_router_reports(r,next).result!="router_compare")throw std::runtime_error("Exact real same scope snapshot compare failed");}else{if(router_reports_comparable(r,next)||router_snapshot_scope(r)==router_snapshot_scope(next))throw std::runtime_error("Actual same endpoint with distinct TLS trust compared");}std::cout<<"PASS actual two owned HTTPS snapshots "<<mode<<"\n";}
 std::cout<<"PASS native router "<<mode<<" "<<r.result<<"\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL router fixture: "<<e.what()<<"\n";return 1;}}
