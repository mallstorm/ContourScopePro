#include "contour/router_win.hpp"
#include "contour/router_profiles_win.hpp"
#include "contour/protected_settings.hpp"
#include <windows.h>
#include <sqlite3.h>
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
constexpr auto profile_key="router-profile-index-dpapi-v1";
void require(bool success,const char* reason){if(!success)throw std::runtime_error(reason);}
template<class F>std::string rejected(F f){try{f();}catch(const std::exception& e){return e.what();}throw std::runtime_error("Invalid saved router operation was accepted");}
int saved_test(const std::string& mode,const RouterEndpoint& endpoint,const RouterScopeEvidence& approved,const std::string& pem,const std::string& user,const std::string& password,const std::string& token){
 struct Directory{std::filesystem::path path;bool owned=false;~Directory(){if(owned){std::error_code ec;std::filesystem::remove_all(path,ec);}}} dir{std::filesystem::temp_directory_path()/("contour-owned-router-profile-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(endpoint.origin.port))};
 dir.owned=std::filesystem::create_directory(dir.path);require(dir.owned,"Owned router profile directory unavailable");Store store(dir.path);const auto allow=[] {return true;};store.set("legacy-router-draft","owned nonsecret untouched sentinel");
 const auto empty=saved_router_profiles(store);require(empty.revision=="absent"&&empty.profiles.empty()&&!store.setting_value(profile_key),"Absent router profile index invented");
 auto save=[&](const std::string& revision,bool confirmed){return save_router_profile(store,revision,endpoint,approved,pem,user,password,confirmed,{},allow);};
 if(mode=="saved-decline"){(void)rejected([&]{save(empty.revision,false);});(void)rejected([&]{save_router_profile(store,empty.revision,endpoint,approved,pem,user,password,true,{},[]{return false;});});require(!store.setting_value(profile_key),"Declined profile save changed Store");std::cout<<"PASS saved router decline no TLS or Store write\n";return 0;}
 auto profile=save(empty.revision,true);const auto current=saved_router_profiles(store);require(current.profiles.size()==1&&current.profiles.front().id==profile.id&&current.revision!=empty.revision,"Protected saved profile index missing");
 const auto raw=store.setting_value(profile_key);require(raw&&raw->find(user)==std::string::npos&&raw->find(password)==std::string::npos,"Plaintext escaped encrypted index");
 auto doc=decrypt_protected_json(*raw);require(doc.dump().find(user)==std::string::npos&&doc.dump().find(password)==std::string::npos&&doc.at("profiles").at(0).contains("credential"),"Credential leaked into decrypted metadata");
 {Store reopened(dir.path,true,false);const auto snap=saved_router_profiles(reopened);require(snap.revision==current.revision&&snap.profiles.front().identity.origin==endpoint.origin.origin()&&snap.profiles.front().id==profile.id,"Protected profile did not reopen exactly");}
 auto read=[&](const std::string& rev,const RouterScopeEvidence& scope,bool confirmed){return read_saved_router_profile(store,rev,profile.id,scope,pem,confirmed,{},allow);};
 if(mode=="saved-good"||mode=="saved-openwrt-good"||mode=="saved-spki-rotate"||mode=="saved-leaf-rotate"||mode=="saved-openwrt-return"){
    auto result=read(current.revision,approved,true);auto has=[&](const std::string& value){return std::any_of(result.facts.begin(),result.facts.end(),[&](const auto& f){return f.detail.find(value)!=std::string::npos;});};
    require(!has(user)&&!has(password)&&!has(token),"Saved credential escaped report");
    if(mode=="saved-good"||mode=="saved-openwrt-good")require(result.state==TaskState::completed&&result.result=="router_read"&&has(mode=="saved-good"?"Owned RouterOS":"Owned OpenWrt"),"Actual saved router read missing");
    else require(result.state==TaskState::failed&&result.result=="router_failed","Saved rotation falsely accepted");
 }else if(mode=="saved-stale"){
    Store other(dir.path,false,false);require(store.compare_exchange_setting("owned-cas",{},""),"Absent setting CAS failed");require(other.setting_value("owned-cas")==std::optional<std::string>("")&&!other.compare_exchange_setting("owned-cas",{},"bad"),"CAS confused missing and empty");require(other.compare_exchange_setting("owned-cas",std::optional<std::string>(""),"changed")&&!store.compare_exchange_setting("owned-cas",std::optional<std::string>(""),"bad")&&store.get("owned-cas")=="changed","CAS stale writer overwrote setting");const std::string with_nul("abc\0tail",8);store.set("owned-cas",with_nul);require(other.setting_value("owned-cas")==std::optional<std::string>(with_nul)&&!other.compare_exchange_setting("owned-cas",std::optional<std::string>("abc"),"bad")&&other.compare_exchange_setting("owned-cas",std::optional<std::string>(with_nul),"exact"),"CAS did not compare explicit byte length including embedded NUL");(void)rejected([&]{save_router_profile(other,empty.revision,endpoint,approved,pem,user,password,true,{},allow);});(void)rejected([&]{read(empty.revision,approved,true);});(void)rejected([&]{delete_router_profile(other,empty.revision,profile.id,true);});
    require(other.setting_value(profile_key)==raw,"Stale operation changed protected index");{Store ro(dir.path,true,false);(void)rejected([&]{delete_router_profile(ro,current.revision,profile.id,true);});(void)rejected([&]{save_router_profile(ro,current.revision,endpoint,approved,pem,user,password,true,{},allow);});}
    (void)rejected([&]{delete_router_profile(store,current.revision,profile.id,false);});(void)rejected([&]{delete_router_profile(store,current.revision,std::string(64,'0'),true);});require(store.setting_value(profile_key)==raw,"Declined deletion changed protected index");delete_router_profile(store,current.revision,profile.id,true);
    const auto deleted=saved_router_profiles(store);require(deleted.profiles.empty()&&deleted.revision!=current.revision&&other.setting_value(profile_key)==store.setting_value(profile_key),"Exact deletion did not persist atomically");
    (void)rejected([&]{delete_router_profile(other,current.revision,profile.id,true);});
 }else if(mode=="saved-duplicate"){
    (void)rejected([&]{save(current.revision,true);});require(store.setting_value(profile_key)==raw,"Duplicate exact profile overwritten");
 }else if(mode=="saved-delete-exact"||mode=="saved-credential-swap"){
    const auto other_endpoint=router_endpoint(endpoint.kind==RouterKind::routeros?RouterKind::openwrt:RouterKind::routeros,endpoint.origin.origin());
    const auto second=save_router_profile(store,current.revision,other_endpoint,approved,pem,user,password,true,{},allow);const auto pair=saved_router_profiles(store);require(pair.profiles.size()==2&&profile.id!=second.id,"Distinct router kinds sharing TLS incorrectly deduplicated");
    if(mode=="saved-delete-exact"){delete_router_profile(store,pair.revision,profile.id,true);const auto remaining=saved_router_profiles(store);require(remaining.profiles.size()==1&&remaining.profiles.front().id==second.id,"Exact delete removed unrelated profile");}
    else{auto swapped=decrypt_protected_json(*store.setting_value(profile_key));std::swap(swapped["profiles"][0]["credential"],swapped["profiles"][1]["credential"]);write_protected_setting(store,profile_key,swapped);const auto snap=saved_router_profiles(store);const auto swapped_raw=store.setting_value(profile_key);const auto error=rejected([&]{read(snap.revision,approved,true);});require(error.find("повреждены")!=std::string::npos&&store.setting_value(profile_key)==swapped_raw,"Credential swap was accepted or changed index");}
 }else if(mode=="saved-read-decline"){
    (void)rejected([&]{read(current.revision,approved,false);});require(store.setting_value(profile_key)==raw,"Declined saved read changed index");
 }else if(mode=="saved-wrong-trust"){
    require(router_profile_trust_matches(profile,pem)&&!router_profile_trust_matches(profile,{}),"Exact saved PEM comparison failed");
    doc["profiles"][0]["credential"]="00";write_protected_setting(store,profile_key,doc);const auto wrong=saved_router_profiles(store);const auto corrupted_raw=store.setting_value(profile_key);
    const auto error=rejected([&]{read_saved_router_profile(store,wrong.revision,profile.id,approved,{},true,{},[]{return true;});});require(error.find("контекст")!=std::string::npos&&store.setting_value(profile_key)==corrupted_raw,"Wrong trust performed nested decrypt or mutated Store");
 }else if(mode=="saved-scope"){
    auto wrong=approved;wrong.network_digest=std::string(64,'a');(void)rejected([&]{read(current.revision,wrong,true);});require(store.setting_value(profile_key)==raw,"Wrong network changed profile");
 }else if(mode=="saved-corrupt"||mode=="saved-rotation-before-decrypt"){
    // Valid protected outer metadata, intentionally invalid nested DPAPI.
    doc["profiles"][0]["credential"]="00";write_protected_setting(store,profile_key,doc);const auto corrupt=saved_router_profiles(store);require(corrupt.profiles.size()==1&&corrupt.profiles[0].id==profile.id,"Metadata listing attempted nested credential decryption");
    const auto corrupted_raw=store.setting_value(profile_key);const auto error=rejected([&]{read(corrupt.revision,approved,true);});
    if(mode=="saved-rotation-before-decrypt")require(error.find("контекст")!=std::string::npos||error.find("не подтвержд")!=std::string::npos,"Rotated TLS did not reject before nested decrypt");
    else require(error.find("повреждены")!=std::string::npos,"Nested credential corruption was not rejected");
    require(store.setting_value(profile_key)==corrupted_raw,"Failed nested read changed protected index");
    if(mode=="saved-corrupt"){for(const auto& malformed:{*corrupted_raw+std::string("\0suffix",7),std::string("\0prefix",7)+*corrupted_raw}){store.set(profile_key,malformed);const auto exact=store.setting_value(profile_key);require(exact==std::optional<std::string>(malformed)&&!store.compare_exchange_setting(profile_key,corrupted_raw,"bad"),"Embedded NUL profile CAS matched a truncated value");(void)rejected([&]{saved_router_profiles(store);});(void)rejected([&]{save(corrupt.revision,true);});(void)rejected([&]{delete_router_profile(store,corrupt.revision,profile.id,true);});require(store.setting_value(profile_key)==exact,"Malformed embedded NUL protected index overwritten");}
        {struct Db{sqlite3* p{};~Db(){if(p)sqlite3_close(p);}} db;require(sqlite3_open16((dir.path/L"contour.sqlite3").c_str(),&db.p)==SQLITE_OK,"Owned SQLite type fixture unavailable");require(sqlite3_exec(db.p,"UPDATE settings SET value=X'3132' WHERE key='router-profile-index-dpapi-v1'",nullptr,nullptr,nullptr)==SQLITE_OK,"Owned non-text protected setting fixture failed");
         (void)rejected([&]{store.setting_value(profile_key);});(void)rejected([&]{store.compare_exchange_setting(profile_key,std::optional<std::string>("12"),"bad");});(void)rejected([&]{saved_router_profiles(store);});(void)rejected([&]{save(corrupt.revision,true);});(void)rejected([&]{delete_router_profile(store,corrupt.revision,profile.id,true);});
         struct Statement{sqlite3_stmt* p{};~Statement(){if(p)sqlite3_finalize(p);}} verify;require(sqlite3_prepare_v2(db.p,"SELECT typeof(value),hex(value) FROM settings WHERE key='router-profile-index-dpapi-v1'",-1,&verify.p,nullptr)==SQLITE_OK&&sqlite3_step(verify.p)==SQLITE_ROW&&std::string(reinterpret_cast<const char*>(sqlite3_column_text(verify.p,0)))=="blob"&&std::string(reinterpret_cast<const char*>(sqlite3_column_text(verify.p,1)))=="3132","Non-text protected index rewritten");}
        store.set(profile_key,"not-a-protected-value");const auto locked=store.setting_value(profile_key);(void)rejected([&]{saved_router_profiles(store);});(void)rejected([&]{save(corrupt.revision,true);});(void)rejected([&]{delete_router_profile(store,corrupt.revision,profile.id,true);});require(store.setting_value(profile_key)==locked,"Locked protected index overwritten or deleted");store.set(profile_key,"");const auto empty_raw=store.setting_value(profile_key);require(empty_raw.has_value()&&empty_raw->empty(),"Owned malformed empty setting missing");(void)rejected([&]{saved_router_profiles(store);});(void)rejected([&]{save(corrupt.revision,true);});(void)rejected([&]{delete_router_profile(store,corrupt.revision,profile.id,true);});require(store.setting_value(profile_key)==empty_raw,"Malformed empty protected index treated as absent");for(const auto& version:{Json(2),Json(1.0)}){auto invalid=doc;invalid["version"]=version;write_protected_setting(store,profile_key,invalid);const auto unsupported=store.setting_value(profile_key);(void)rejected([&]{saved_router_profiles(store);});(void)rejected([&]{save(corrupt.revision,true);});(void)rejected([&]{delete_router_profile(store,corrupt.revision,profile.id,true);});require(store.setting_value(profile_key)==unsupported,"Unsupported profile schema overwritten");}}
 }else throw std::runtime_error("Unknown saved profile fixture mode");
 require(store.get("legacy-router-draft")=="owned nonsecret untouched sentinel","Unexpected legacy draft migration");
 std::cout<<"PASS native protected saved router "<<mode<<" exact bound identity and atomic index\n";return 0;
}
}
int main(int argc,char** argv){try{
 if(argc!=3&&argc!=4)return 2;auto port=std::stoi(argv[1]);if(port<1||port>65535)return 2;
 const std::string mode=argv[2],user="fixture-user",password="fixture-password",token="1234567890abcdef1234567890abcdef";
 auto kind=mode=="openwrt"||mode=="openwrt-fallback"||mode=="wrong-id"||mode.starts_with("pinned-openwrt-")||mode.starts_with("saved-openwrt-")?RouterKind::openwrt:RouterKind::routeros;
 auto endpoint=router_endpoint(kind,"https://127.0.0.1:"+std::to_string(port));
 std::stop_source stop;if(mode=="cancel")stop.request_stop();std::string pem;if(argc==4)pem=read_router_ca_file(std::filesystem::path(argv[3]));auto approved=observe_router_scope(endpoint);if(approved.raw_key.empty()||!approved.loopback)throw std::runtime_error("Actual owned loopback approval observation absent");
 if(mode.starts_with("saved-"))return saved_test(mode,endpoint,approved,pem,user,password,token);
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
