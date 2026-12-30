#include "contour/site_watch.hpp"
#include "contour/profiles_win.hpp"
#include "contour/scanner_rating_win.hpp"
#include "contour/subscription_win.hpp"
#include "contour/protected_settings.hpp"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <atomic>
#include <sqlite3.h>
#include <future>
#include <chrono>
using namespace contour;
namespace {
void require(bool yes,const char* error){if(!yes)throw std::runtime_error(error);}
struct Temp {std::filesystem::path path=std::filesystem::temp_directory_path()/(L"contour-profiles-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
~Temp(){std::error_code ec;std::filesystem::remove_all(path,ec);}};
}
int main(){try{Temp dir;
constexpr auto secret="socks5://user:private-test-secret@127.0.0.1:1080";
{Store store(dir.path);
require(saved_profiles(store).empty(),"Initial list not empty");
require(save_profile(store,secret),"Save failed");
require(saved_profiles(store).front().id=="ed1beb5ae88b05349003c57269c08f5f90fdd122c9c3eba2c263c58f3d2a1bce","Stable original SHA-256 profile ID");
require(!save_profile(store,std::string(secret)+"#duplicate"),"Duplicate accepted");
require(save_profile(store,"http://127.0.0.1:3128"),"Second profile failed");
const auto batch=parse_subscription(std::string(secret)+"\nhttp://127.0.0.1:3129\ninvalid\nhttp://127.0.0.1:3129#repeat");auto receipt=import_profiles(store,batch);require(receipt.added==1&&receipt.duplicates==2&&receipt.invalid==1,"Atomic batch counts");
require(import_profiles(store,batch).added==0,"Repeated import duplicated profiles");
auto blob=store.get("gateway-profiles-dpapi-v1");require(!blob.empty()&&blob.find("private-test-secret")==std::string::npos&&blob.find("socks5://")==std::string::npos,"Plaintext stored");
}
{Store store(dir.path);auto profiles=saved_profiles(store);require(profiles.size()==3&&profiles[0].port==1080,"Reopen lost profiles");for(std::size_t i=0;i<profiles.size();++i)require(profiles[i].id==profile_id(load_profile(store,i)),"Saved row identity differs from decrypted canonical profile");require(load_profile(store,0).password=="private-test-secret","DPAPI roundtrip");remove_profile(store,1);require(saved_profiles(store).size()==2,"Delete failed");auto b=store.get("gateway-profiles-dpapi-v1");b[b.size()/2]=b[b.size()/2]=='a'?'b':'a';store.set("gateway-profiles-dpapi-v1",b);bool failed=false;try{save_profile(store,"http://127.0.0.1:4444");}catch(...){failed=true;}require(failed&&store.get("gateway-profiles-dpapi-v1")==b,"Damaged vault overwritten");}

{Temp protocol_vault;const std::string wg="[Interface]\nPrivateKey = mP+o4jHWOAtKB6sXJe8NY0EUCVSBrhFWkVgm8fKCtlA=\nAddress = 10.66.0.2/32\n[Peer]\nPublicKey = EMHSWpFPwmvg6Th869cJZKKVH5Wy9Nb3FWXECBQDZBA=\nAllowedIPs = 0.0.0.0/0\nEndpoint = server.example.com:51820\n";
const std::string masked="hy2://fixture-secret@example.com:443?obfs=salamander&obfs-password=fixture-mask";
{
Store store(protocol_vault.path);auto plan=parse_subscription(wg);require(plan.uris.size()==1&&import_profiles(store,plan).added==1,"WG profile INI imported");require(import_profiles(store,plan).duplicates==1,"WG repeat dedup");
auto distinct=wg;distinct.replace(distinct.find("0.0.0.0/0"),9,"10.0.0.0/8");require(import_profiles(store,parse_subscription(distinct)).added==1,"different allowed IPs distinct profile");
require(save_profile(store,masked),"Hysteria2 DPAPI profile");require(save_profile(store,"hy2://fixture-secret@example.com:443?obfs=salamander&obfs-password=other-mask"),"different obfs distinct profile");
auto encrypted=store.get("gateway-profiles-dpapi-v1");require(encrypted.find("mP+o4jHWOAtKB6")==std::string::npos&&encrypted.find("wireguard://")==std::string::npos&&encrypted.find("fixture-mask")==std::string::npos,"WG/HY2 keys not plaintext");
}{Store store(protocol_vault.path);auto profiles=saved_profiles(store);require(profiles.size()==4,"WG/HY2 reopened");
auto p=load_profile(store,0);require(p.protocol=="wireguard"&&p.wireguard["noKernelTun"]==true&&p.wireguard["peers"][0]["allowedIPs"][0]=="0.0.0.0/0","WG settings persisted");
require(load_profile(store,2).obfs_password=="fixture-mask","HY2 obfs persisted");}}
{Temp alternate;const std::string secret="tuic://12345678-1234-1234-1234-123456789abc:owned-tuic-test@example.com:443?sni=example.com";
{Store store(alternate.path);auto batch=parse_subscription(secret+"\nanytls://owned-anytls-test@example.com:443?sni=example.com\nsocks4://fixture@127.0.0.1:1080\nsocks4a://fixture@127.0.0.1:1080");require(batch.uris.size()==4&&import_profiles(store,batch).added==4,"Alternate subscription import");require(import_profiles(store,batch).duplicates==4,"Alternate dedup");auto encrypted=store.get("gateway-profiles-dpapi-v1");require(encrypted.find("owned-tuic-test")==std::string::npos&&encrypted.find("owned-anytls-test")==std::string::npos,"Alternate credentials encrypted");}
{Store store(alternate.path);require(saved_profiles(store).size()==4&&load_profile(store,0).protocol=="tuic"&&load_profile(store,1).protocol=="anytls"&&load_profile(store,3).protocol=="socks4a","Alternate DPAPI reopen");}}
{Temp watches;SiteWatch w;w.target="https://example.com/";w.rule=SiteRule::parse("200","private-watch-fixture");w.enabled=false;{
Store store(watches.path);write_protected_setting(store,"site-watches-v1",site_watches_json({w}));auto encrypted=store.get("site-watches-v1");require(!encrypted.empty()&&encrypted.find("private-watch-fixture")==std::string::npos,"Watch marker encrypted");
}{Store store(watches.path);auto restored=site_watches_from_json(read_protected_setting(store,"site-watches-v1"));require(restored.size()==1&&!restored[0].enabled&&restored[0].rule.marker=="private-watch-fixture","Site watch DPAPI persists and remains disabled");}}
{Temp metrics;const std::string token="metrics-test-private-synthetic";{
Store store(metrics.path);write_protected_setting(store,"seo-gsc-token-v1",Json(token));
auto cipher=store.get("seo-gsc-token-v1");require(!cipher.empty()&&cipher.find(token)==std::string::npos,"Metrics token encrypted");
}{Store store(metrics.path);require(read_protected_setting(store,"seo-gsc-token-v1")==token,"Metrics token reopens");store.set("seo-gsc-token-v1","");require(store.get("seo-gsc-token-v1").empty(),"Forget metrics credential");}}
{Temp tv;auto playlist=parse_m3u("#EXTM3U\n#EXTINF:-1 tvg-id=\"fixture\",Fixture\nhttps://example.test/live?token=iptv-private-test-secret\n");{
Store store(tv.path);write_protected_setting(store,"iptv-channels-v1",channel_list_json(playlist.channels));auto raw=store.get("iptv-channels-v1");require(!raw.empty()&&raw.find("iptv-private-test-secret")==std::string::npos,"IPTV playlist must be encrypted");
}{Store store(tv.path);auto restored=channel_list_from_json(read_protected_setting(store,"iptv-channels-v1"));require(restored.size()==1&&restored[0].url==playlist.channels[0].url,"IPTV protected reopen");
auto before=store.get("iptv-channels-v1");bool rejected=false;try{auto invalid=playlist.channels;invalid.push_back(invalid.front());write_protected_setting(store,"iptv-channels-v1",channel_list_json(invalid));}catch(...){rejected=true;}require(rejected&&store.get("iptv-channels-v1")==before,"IPTV invalid replacement preserves old playlist");}}
{Temp epg;GuideCache c; c.source_url="https://example.test/epg.xml?secret=owned-epg-token";c.updated_at="2026-12-27T00:00:00Z";
for(int i=0;i<2000;++i)c.guide.programs.push_back({"channel",std::string(400,'A')+std::to_string(i),100+i*60,160+i*60});
{Store store(epg.path);save_guide_cache(store,c);auto manifest=Json::parse(store.get("iptv-epg-manifest-v1"));require(manifest["chunks"].get<unsigned>()>1,"EPG chunking");auto slot=manifest["slot"].get<std::string>();require(store.get("iptv-epg-meta-dpapi-v1-"+slot).find("owned-epg-token")==std::string::npos,"EPG source not encrypted");}
{Store store(epg.path);auto restored=load_guide_cache(store);require(restored.guide.programs.size()==2000&&restored.source_url==c.source_url&&restored.guide.programs[1000].title==c.guide.programs[1000].title,"EPG protected reopen");
auto before=store.get("iptv-epg-manifest-v1");auto invalid=c;invalid.guide.programs.back().end=0;bool rejected=false;try{save_guide_cache(store,invalid);}catch(...){rejected=true;}require(rejected&&store.get("iptv-epg-manifest-v1")==before&&load_guide_cache(store).guide.programs.size()==2000,"EPG old guide lost on failure");
auto next=c;next.guide.programs.resize(1);save_guide_cache(store,next);require(load_guide_cache(store).guide.programs.size()==1,"EPG replacement");}}
{Temp cache_dir;SourceCache cache{"2026-12-26T23:30:00Z",{}};
for(unsigned i=0;i<2000;++i)cache.rows.push_back({"socks5://user:"+std::string(200,'x')+"@server.example.com:"+std::to_string(10000+i),"Fixture"});
{Store store(cache_dir.path);require(load_source_cache(store).rows.empty(),"initial source cache");
save_source_cache(store,cache);auto m=Json::parse(store.get("source-cache-manifest-v1"));require(m.at("chunks").get<unsigned>()>1,"source chunking");
auto key="source-cache-dpapi-v1-"+m.at("slot").get<std::string>()+"-0";auto raw=store.get(key);require(!raw.empty()&&raw.find("socks5://")==std::string::npos,"source cache plaintext");}
{Store store(cache_dir.path);auto c=load_source_cache(store);require(c.rows.size()==2000&&c.rows[1000].uri==cache.rows[1000].uri&&c.fetched_at==cache.fetched_at,"reopen source cache");
auto manifest=store.get("source-cache-manifest-v1");auto invalid=cache;invalid.rows.push_back({"direct","invalid"});bool failed=false;try{save_source_cache(store,invalid);}catch(...){failed=true;}require(failed&&store.get("source-cache-manifest-v1")==manifest&&load_source_cache(store).rows.size()==2000,"failed source transaction retained old cache");
SourceCache next{"2026-12-26T23:35:00Z",{{"http://server.example.com:8080","New"}}};save_source_cache(store,next);require(load_source_cache(store).rows.size()==1&&load_source_cache(store).rows[0].uri==next.rows[0].uri,"replace source cache");
auto m=Json::parse(store.get("source-cache-manifest-v1"));auto key="source-cache-dpapi-v1-"+m.at("slot").get<std::string>()+"-0";auto raw=store.get(key);raw[raw.size()/2]=raw[raw.size()/2]=='a'?'b':'a';store.set(key,raw);failed=false;try{(void)load_source_cache(store);}catch(...){failed=true;}require(failed,"damaged source cache rejected");}}

{Temp capacity_dir;SourceCache capacity{"2026-12-28T20:00:00Z",{}};capacity.rows.reserve(30000);
for(unsigned i=0;i<30000;++i)capacity.rows.push_back({"http://127.0.0.1:"+std::to_string(10000+i),"Owned offline capacity fixture","owned"});
capacity.rows[0].measured_at="2026-12-28T18:00:00Z";capacity.rows[0].previous_state="reachable";capacity.rows[0].previous_https_ms=42;capacity.rows[0].source_ids={"owned","shared-owned"};capacity.source_states["owned"]={{"url","https://127.0.0.1/source"},{"protocol","http"},{"etag","owned-etag"},{"complete",true},{"count",30000}};
{Store writer(capacity_dir.path);save_source_cache(writer,capacity);}
{Store reader(capacity_dir.path,true);auto loaded=load_source_cache(reader);require(loaded.rows.size()==30000&&loaded.rows.front().uri==capacity.rows.front().uri&&loaded.rows.back().uri==capacity.rows.back().uri&&loaded.rows[0].measured_at==capacity.rows[0].measured_at&&loaded.rows[0].previous_state=="reachable"&&loaded.rows[0].previous_https_ms==42&&loaded.rows[0].source_ids==capacity.rows[0].source_ids&&loaded.source_states==capacity.source_states,"30k encrypted source cache capacity and historical validators");}
{Store rating_store(capacity_dir.path,false,false);ScannerRatingScope scope{scanner_scope_digest("owned-offline-network"),scanner_source_criteria()};std::vector<ScannerRatingUpdate> updates;updates.reserve(capacity.rows.size());
 for(std::size_t i=0;i<capacity.rows.size();++i)updates.push_back({profile_id(GatewayProfile::parse(capacity.rows[i].uri)),i%2? -1:42,"2026-12-29T00:00:00Z"});
 auto written=save_scanner_ratings(rating_store,scope,updates);require(written.saved==30000&&!written.failed,"30k offline rating bucket writes");
 auto read=load_scanner_ratings(rating_store,scope);require(read.size()==30000&&read.at(updates[0].profile).successes==1&&read.at(updates[1].profile).successes==0,"30k actual DPAPI rating round-trip");
 auto other=scope;other.network=scanner_scope_digest("other-network");require(load_scanner_ratings(rating_store,other).empty(),"Network rating scope isolation");
 other=scope;other.criteria=scanner_saved_criteria(Url::parse("https://owned.example/path?token=private"),200);require(load_scanner_ratings(rating_store,other).empty(),"Exact criteria isolation");
 for(int n=0;n<25;++n)require(save_scanner_ratings(rating_store,scope,{{updates[0].profile,50,"2026-12-29T00:00:01Z"}}).saved==1,"Bounded rating update");
 auto recent=load_scanner_ratings(rating_store,scope,{updates[0].profile});require(recent.at(updates[0].profile).checks==20&&recent.at(updates[0].profile).median_ms==50&&recent.at(updates[0].profile).last_success,"Last20 actual fixture values and median");
 require(rating_store.get("scanner-rating-v1-"+updates[0].profile.substr(0,2)).find(updates[0].profile)==std::string::npos,"Scanner rating identity plaintext leak");
 std::atomic_bool ok{true};auto alternate_scope=scope;alternate_scope.criteria=scanner_saved_criteria(Url::parse("https://owned.example/other"),204);
 std::thread first([&]{try{Store writer(capacity_dir.path,false,false);if(save_scanner_ratings(writer,scope,{{updates[0].profile,61,"2026-12-29T00:00:02Z"}}).saved!=1)ok=false;}catch(...){ok=false;}}),second([&]{try{Store writer(capacity_dir.path,false,false);if(save_scanner_ratings(writer,alternate_scope,{{updates[0].profile,73,"2026-12-29T00:00:02Z"}}).saved!=1)ok=false;}catch(...){ok=false;}});first.join();second.join();
 require(ok&&load_scanner_ratings(rating_store,scope,{updates[0].profile}).at(updates[0].profile).at=="2026-12-29T00:00:02Z"&&load_scanner_ratings(rating_store,alternate_scope,{updates[0].profile}).at(updates[0].profile).median_ms==73,"Concurrent same-bucket differing criteria preserved");
}
std::cout<<"PASS 30000 offline source identifiers and synthetic capacity rating observations encrypted/reopened; no candidate was probed\n";}

{Temp receipt_dir;const auto digest=[](const std::string& value){return scanner_scope_digest(value);};
 auto net=digest("owned-network"),profile=digest("owned-profile"),registry=digest("owned registry edition");
 auto def=incremental_source_definition(registry,"owned","https://owned.example/source","http",digest),val=incremental_source_validators("\"owned\"","Tue, 29 Dec 2026 12:00:00 GMT",digest);
 auto scope=incremental_selected_scope(registry,{{"owned",def}},digest);
 require(incremental_sha(def)&&incremental_sha(val)&&incremental_sha(scope)&&incremental_source_definition(registry,"owned","https://owned.example/other","http",digest)!=def&&
     incremental_source_definition(registry,"owned","https://owned.example/source","socks5",digest)!=def&&incremental_source_definition(digest("new registry"),"owned","https://owned.example/source","http",digest)!=def&&
     incremental_source_validators("bad\r\nHeader","",digest).empty(),"definition/edition/path/protocol and exact validated request headers");
 IncrementalCriteria cp{digest("target URL, expected 204, marker"),digest("independent strict control URLs+codes"),digest("pinned direct source protocol transport"),digest("exact TCP/HTTPS timeout policy"),digest("parser and scanner semantic version")};
 auto criteria=incremental_criteria(cp,digest);require(incremental_sha(criteria),"exact criteria fingerprint");
 for(int i=0;i<5;++i){auto changed=cp;std::string* fields[]={&changed.target_policy,&changed.control_policy,&changed.transport_policy,&changed.timeouts,&changed.semantics};*fields[i]=digest("changed");require(incremental_criteria(changed,digest)!=criteria,"each exact criteria dimension invalidates");}
 auto old=incremental_source_membership(def,val,{profile,digest("other")},true,false,digest);
 auto same=incremental_source_membership(def,val,{digest("other"),profile},true,false,digest);
 require(old&&same&&*old==*same&&incremental_source_304(*old,*same,val,true,false),"exact complete independent 304 membership");
 auto changed=incremental_source_membership(def,val,{digest("other"),digest("replacement")},true,false,digest);
 require(changed&&!incremental_source_304(*old,*changed,val,true,false)&&!incremental_source_304(*old,*same,digest("wrong"),true,false)
     &&!incremental_source_304(*old,*same,val,false,false)&&!incremental_source_304(*old,*same,val,true,true),"different membership/validator/unavailable/cancel cannot revalidate");
 require(!incremental_source_membership(def,val,{profile,profile},true,false,digest)&&!incremental_source_membership(def,val,{profile},true,true,digest)&&!incremental_source_membership(def,val,{profile},false,false,digest),"ambiguous duplicate/truncated source unknown");
 std::stop_source cancelled;auto cancel_digest=[&](const std::string& v){cancelled.request_stop();return digest(v);};
 require(!incremental_source_membership(def,val,{profile},true,false,cancel_digest,cancelled.get_token()),"cancelled membership no receipt");
 auto inventory=IncrementalSourceInventory::build(def,val,{profile,digest("other")},true,false,digest);
 require(inventory&&inventory->contains(profile)&&!inventory->contains(digest("missing profile")),"exact independent member lookup");
 const std::map<std::string,IncrementalSourceInventory> inv{{"owned",*inventory}};
 auto provenance=incremental_row_provenance(profile,scope,{"owned"},inv,digest);
 require(provenance==incremental_provenance(scope,{{"owned",*old}},digest)&&incremental_row_provenance(digest("foreign"),scope,{"owned"},inv,digest).empty()&&
     incremental_row_provenance(profile,scope,{"owned","missing"},inv,digest).empty()&&incremental_row_provenance(profile,scope,{"owned","owned"},inv,digest).empty(),"row must belong to every exact provenance source; ambiguity unknown");
 require(incremental_sha(provenance)&&incremental_provenance(scope,{{"owned",*changed}},digest)!=provenance&&
     incremental_provenance(digest("different selection"),{{"owned",*old}},digest)!=provenance&&incremental_provenance(scope,{{"owned",{}}},digest).empty(),"exact selection/source membership provenance");
 constexpr std::int64_t now=1798675200;
 std::vector<IncrementalCandidate> rows;rows.reserve(30000);
 const auto id=[](std::size_t i){auto d=std::to_string(i);return std::string(64-d.size(),'0')+d;};
 for(std::size_t i=0;i<30000;++i){IncrementalCandidate row{id(i),provenance,{}};
     if(i>=10000)row.receipt=SourceScanReceipt{row.profile,provenance,net,criteria,i<20000?now-419:i<21000?now-420-static_cast<std::int64_t>(i-20000):now-1000,i<21000?IncrementalMeasured::working:IncrementalMeasured::nonworking};
     rows.push_back(std::move(row));}
 auto plan=incremental_scan_plan(rows,net,criteria,now,now-1,true);
 require(plan.valid&&!plan.cancelled&&plan.untested==10000&&plan.due_working==150&&plan.deferred_due==850&&plan.fresh_working==10000&&plan.manual_nonworking==9000&&plan.indexes.size()==10150&&plan.indexes.front()==0&&plan.indexes[9999]==9999&&plan.indexes[10000]==20999&&plan.indexes.back()==20850,"30k exact new/due/negative/fresh plan and oldest first cap");
 std::vector<IncrementalCandidate> boundary{rows[10000],rows[20000]};auto b=incremental_scan_plan(boundary,net,criteria,now,0,true);
 require(b.fresh_working==1&&b.due_working==1&&b.indexes==std::vector<std::size_t>{1},"419/420 UTC due boundary");
 boundary[0].receipt->measured_utc=now+1;b=incremental_scan_plan(boundary,net,criteria,now,0,true);require(b.untested==2&&!b.due_working,"future exact receipt invalidates clock globally");
 boundary={rows[10000],rows[20000]};require(incremental_scan_plan(boundary,net,criteria,now,now+1,true).untested==2&&incremental_scan_plan(boundary,net,criteria,now,0,false).untested==2,"clock rollback/untrusted now all untested");
 require(incremental_scan_plan(boundary,digest("other network"),criteria,now,0,true).untested==2&&incremental_scan_plan(boundary,net,digest("other criteria"),now,0,true).untested==2,"foreign scope no skip");
 boundary[0].provenance=digest("new provenance");boundary[1].profile=digest("wrong profile");require(incremental_scan_plan(boundary,net,criteria,now,0,true).untested==2,"foreign profile/provenance no skip");
 boundary={rows[10000],rows[10000]};require(incremental_scan_plan(boundary,net,criteria,now,0,true).untested==2,"ambiguous duplicate rows no skip");
 auto stopped=incremental_scan_plan(rows,net,criteria,now,0,true,cancelled.get_token());require(stopped.cancelled&&!stopped.valid&&stopped.indexes.empty(),"cancelled plan no partial dispatch");
 Store writer(receipt_dir.path);SourceCache cache{"2026-12-30T00:00:00Z",{{"http://127.0.0.1:19991","Owned fixture","owned"}}};
 auto actual=profile_id(GatewayProfile::parse(cache.rows[0].uri));save_source_cache(writer,cache);
 require(!load_source_cache(writer).rows[0].scan_receipt,"legacy row no fabricated receipt");
 auto actual_inventory=IncrementalSourceInventory::build(def,val,{actual},true,false,digest);require(bool(actual_inventory),"owned cache exact membership");
 auto actual_provenance=incremental_row_provenance(actual,scope,{"owned"},{{"owned",*actual_inventory}},digest);
 SourceScanReceipt receipt{actual,actual_provenance,net,criteria,now,IncrementalMeasured::working};cache.rows[0].scan_receipt=receipt;save_source_cache(writer,cache);
 auto manifest=writer.get("source-cache-manifest-v1");auto m=Json::parse(manifest);auto key="source-cache-dpapi-v1-"+m.at("slot").get<std::string>()+"-0";
 auto raw=writer.get(key);require(raw.find(actual)==std::string::npos&&raw.find(actual_provenance)==std::string::npos&&load_source_cache(writer).rows[0].scan_receipt==receipt,"actual encrypted scoped receipt round trip");
 auto invalid=cache;invalid.rows[0].scan_receipt->profile=digest("foreign");bool failed=false;try{save_source_cache(writer,invalid);}catch(...){failed=true;}
 require(failed&&writer.get("source-cache-manifest-v1")==manifest&&writer.get(key)==raw&&load_source_cache(writer).rows[0].scan_receipt==receipt,"invalid new receipt retains exact prior manifest/chunk");
 invalid=cache;invalid.rows.resize(source_total_entries+1);failed=false;try{save_source_cache(writer,invalid);}catch(...){failed=true;}
 require(failed&&writer.get("source-cache-manifest-v1")==manifest&&writer.get(key)==raw,"cache size limit retains prior manifest/chunk");
 auto chunk=read_protected_setting(writer,key);auto actual_json=chunk[0]["scan_receipt"];
 for(int kind=0;kind<4;++kind){auto bad=actual_json;if(kind==0)bad["v"]=1.0;else if(kind==1)bad["utc"]="invalid";else if(kind==2)bad["profile"]=digest("foreign");else bad["extra"]=true;
     chunk[0]["scan_receipt"]=bad;write_protected_setting(writer,key,chunk);auto corrupt=writer.get(key);auto read=load_source_cache(writer);
     require(read.rows.size()==1&&!read.rows[0].scan_receipt&&writer.get(key)==corrupt&&writer.get("source-cache-manifest-v1")==manifest,"malformed optional receipt ignored without rewriting protected cache");
 }
 chunk[0].erase("scan_receipt");write_protected_setting(writer,key,chunk);
 require(!load_source_cache(writer).rows[0].scan_receipt&&load_source_cache(writer).rows[0].uri==cache.rows[0].uri,"old schema/downgrade row remains readable, freshness gone");
 std::cout<<"PASS incremental 30000 offline selector 10000 untested +150 due, 850 deferred, 10000 fresh, 9000 manual; exact provenance/criteria/time/cancel and DPAPI receipt legacy/malformed/atomic cap; no candidates probed\n";
}

{Temp cache_gate;Store writer(cache_gate.path);SourceCache original{"2026-12-30T00:00:00Z",{{"http://127.0.0.1:19001","Owned original","owned"}}};
 original.rows[0].source_ids={"owned"};original.source_states["owned"]={{"complete",true},{"count",1}};save_source_cache(writer,original);
 const auto manifest=writer.setting_value("source-cache-manifest-v1");require(bool(manifest),"Initial cache manifest missing");
 const auto active=Json::parse(*manifest).at("slot").get<std::string>();const std::string inactive=active=="a"?"b":"a";
 const auto chunk_key="source-cache-dpapi-v1-"+active+"-0",metadata_key="source-cache-meta-dpapi-v2-"+active;
 const auto chunk=writer.setting_value(chunk_key),metadata=writer.setting_value(metadata_key);
 SourceCache next=original;next.fetched_at="2026-12-30T00:01:00Z";next.rows[0].uri="http://127.0.0.1:19002";next.source_states["owned"]["count"]=1;
 struct Sql{sqlite3* db=nullptr;~Sql(){if(db)sqlite3_close(db);}} sql;
 require(sqlite3_open16((cache_gate.path/"contour.sqlite3").c_str(),&sql.db)==SQLITE_OK,"Owned SQLite failure setup");
 auto command=[&](const char* q){require(sqlite3_exec(sql.db,q,nullptr,nullptr,nullptr)==SQLITE_OK,"Owned SQLite trigger operation");};
 command("CREATE TRIGGER owned_source_manifest_abort BEFORE UPDATE ON settings WHEN NEW.key='source-cache-manifest-v1' BEGIN SELECT RAISE(ABORT,'owned manifest abort'); END");
 bool refused=false;try{save_source_cache(writer,next);}catch(...){refused=true;}
 require(refused&&writer.setting_value("source-cache-manifest-v1")==manifest&&writer.setting_value(chunk_key)==chunk&&writer.setting_value(metadata_key)==metadata,"Actual manifest transaction failure changed prior cache");
 require(read_protected_setting(writer,"source-cache-dpapi-v1-"+inactive+"-0").at(0).at("uri")==next.rows[0].uri,"Actual inactive write did not precede manifest failure");
 require(load_source_cache(writer).rows[0].uri==original.rows[0].uri,"Failed manifest made inactive row readable");
 command("DROP TRIGGER owned_source_manifest_abort");
 // Real in-flight writer queued behind the exact shared mutex; stop revokes it
 // before publication. No test callback is installed in source-cache code.
 struct Mutex{HANDLE h=CreateMutexW(nullptr,FALSE,L"Global\\ContourScopeSourceCacheWriter-v1");bool held=false;~Mutex(){if(held)ReleaseMutex(h);if(h)CloseHandle(h);}} hold;
 require(hold.h&&WaitForSingleObject(hold.h,1000)==WAIT_OBJECT_0,"Owned source writer mutex");hold.held=true;
 std::stop_source cancelled;std::promise<void> entered;auto ready=entered.get_future();std::atomic_bool denied=false;
 std::jthread pending([&]{try{Store other(cache_gate.path,false,false);entered.set_value();save_source_cache(other,next,cancelled.get_token());}catch(...){denied=true;}});
 require(ready.wait_for(std::chrono::seconds(2))==std::future_status::ready,"Owned queued writer did not enter");
 std::this_thread::sleep_for(std::chrono::milliseconds(120));cancelled.request_stop();pending.join();
 require(denied&&writer.setting_value("source-cache-manifest-v1")==manifest&&writer.setting_value(chunk_key)==chunk&&writer.setting_value(metadata_key)==metadata,"Cancelled queued writer changed prior cache");
 ReleaseMutex(hold.h);hold.held=false;
 save_source_cache(writer,next);require(load_source_cache(writer).rows[0].uri==next.rows[0].uri&&writer.setting_value("source-cache-manifest-v1")!=manifest&&writer.get(chunk_key).empty(),"Subsequent exact commit failed");
 const auto captured=load_source_cache(writer).revision;SourceCache later=next;later.rows[0].uri="http://127.0.0.1:19003";
 const auto captured_slot=Json::parse(*captured.raw).at("slot").get<std::string>();
 {Store competing(cache_gate.path,false,false);save_source_cache(competing,later);later.rows[0].uri="http://127.0.0.1:19004";save_source_cache(competing,later);}
 const auto current=load_source_cache(writer);const auto current_raw=writer.setting_value("source-cache-manifest-v1");const auto current_slot=Json::parse(*current_raw).at("slot").get<std::string>();const std::string inactive_slot=current_slot=="a"?"b":"a";
 const auto current_chunk=writer.setting_value("source-cache-dpapi-v1-"+current_slot+"-0"),current_meta=writer.setting_value("source-cache-meta-dpapi-v2-"+current_slot),inactive_chunk=writer.setting_value("source-cache-dpapi-v1-"+inactive_slot+"-0"),inactive_meta=writer.setting_value("source-cache-meta-dpapi-v2-"+inactive_slot);
 require(current.revision!=captured&&current_slot==captured_slot&&current.rows[0].uri==later.rows[0].uri&&current.fetched_at==next.fetched_at,"Actual same-shape competing writer ABA revision did not change");
 refused=false;try{save_source_cache(writer,original,{}, {},&captured);}catch(...){refused=true;}
 require(refused&&writer.setting_value("source-cache-manifest-v1")==current_raw&&writer.setting_value("source-cache-dpapi-v1-"+current_slot+"-0")==current_chunk&&writer.setting_value("source-cache-meta-dpapi-v2-"+current_slot)==current_meta&&writer.setting_value("source-cache-dpapi-v1-"+inactive_slot+"-0")==inactive_chunk&&writer.setting_value("source-cache-meta-dpapi-v2-"+inactive_slot)==inactive_meta,"Stale expected revision wrote inactive or current cache");
 save_source_cache(writer,original,{}, {},&current.revision);require(load_source_cache(writer).rows[0].uri==original.rows[0].uri,"Fresh expected revision did not commit");
 std::cout<<"PASS actual two same-shape competing commits/ABA: stale original manifest rejected before inactive writes, fresh revision commits\n";
 std::cout<<"PASS actual SQLite manifest abort after inactive DPAPI write, queued cancellation preserves exact previous values, subsequent commit succeeds\n";
}

{Temp registry_dir;std::filesystem::create_directories(registry_dir.path);auto target=registry_dir.path/L"dns-registry.json";
Json valid={{"version",1},{"updated","2026-12-25T22:30:50Z"},{"providers",Json::array({Json{{"id","fixture"},{"name","Fixture"},{"enabled",false},{"protocols",{{"doh","https://resolver.example.com/dns-query"}}}}})}};
{std::ofstream f(target,std::ios::binary);f<<valid.dump();}
auto read=[&](){std::ifstream f(target,std::ios::binary);return Json::parse(f);};
auto bad=valid;bad["providers"][0]["protocols"]["doh"]="https://127.0.0.1/dns-query";
bool failed=false;try{install_dns_registry(target,bad.dump());}catch(...){failed=true;}require(failed&&read()==valid,"invalid DNS registry replaced working file");
auto next=valid;next["updated"]="2026-12-26T23:39:00Z";std::stop_source stopped;stopped.request_stop();failed=false;try{install_dns_registry(target,next.dump(),stopped.get_token());}catch(...){failed=true;}require(failed&&read()==valid,"cancel changed DNS registry");
require(install_dns_registry(target,next.dump())==next&&read()==next,"atomic validated DNS registry replacement");}
std::cout<<"PASS real DPAPI profile persistence / duplicates / corruption / deletion\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL protected profile test: "<<e.what()<<"\n";return 1;}}
