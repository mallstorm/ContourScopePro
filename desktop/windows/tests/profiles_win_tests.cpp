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
