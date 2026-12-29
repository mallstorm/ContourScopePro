#include "contour/batch.hpp"
#include "contour/dns_provider_mark.hpp"
#include "contour/dns_region.hpp"
#include <set>
#include "contour/import.hpp"
#include "contour/store.hpp"
#include <sqlite3.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace contour;
namespace {
int checks=0;
void require(bool value,const char* name){++checks;if(!value)throw std::runtime_error(name);}
template<class F>void rejects(F f,const char* name){bool denied=false;try{f();}catch(const std::exception&){denied=true;}require(denied,name);}
Report probe_result(const Url& url){Report r;r.state=TaskState::completed;r.result=url.path=="/403"?"access_denied":"success";r.started=utc_now();r.finished=r.started;r.facts={{"HTTP","response",url.path=="/403"?"403":"200",0}};return r;}
void sql(sqlite3* db,const std::string& text){char* error=nullptr;if(sqlite3_exec(db,text.c_str(),nullptr,nullptr,&error)!=SQLITE_OK){std::string s=error?error:"SQL error";sqlite3_free(error);throw std::runtime_error(s);}}
struct Directory {
    std::filesystem::path path=std::filesystem::temp_directory_path()/("contour-parity-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Directory(){std::filesystem::create_directories(path);}~Directory(){std::error_code e;std::filesystem::remove_all(path,e);}
};
}
int main(){
 try{
    using R=DnsRegionKind;
    require(declared_dns_region("geohide-eu","eu.geohide.ru").kind==R::declared&&declared_dns_region("geohide-us","us.geohide.ru").key=="US","GeoHide provider-declared regions, not measured countries");
    require(declared_dns_region("magicdns","dns.magicdns.ru").key=="DE + FI"&&declared_dns_region("magicdns-alt","api.magicinfo.art").key=="DE + FI"&&declared_dns_region("magicdns-ru","ru.magicdns.ru").key=="RU-релей","MagicDNS declared nodes and reserve relay");
    require(declared_dns_region("malw-link-cloudflare","5u35p8m9i7.cloudflare-gateway.com").kind==R::anycast&&declared_dns_region("malw-link","dns.malw.link").kind==R::unknown,"Only exact documented Cloudflare Gateway variant is Anycast");
    require(declared_dns_region("geohide-eu","eu.geohide.ru.example.com").kind==R::unknown&&declared_dns_region("magicdns","ru.magicdns.ru").kind==R::unknown&&declared_dns_region("dns-ai","dns.dns-ai.ru.example.com").kind==R::unknown&&declared_dns_region("geodema","dns.geodema.love").kind==R::unknown,"Region not guessed from suffix, mismatched endpoint, name or service exit");
    require(declared_dns_region("dns-ai","dns.dns-ai.ru").kind==R::declared&&declared_dns_region("dns-ai","dns.dns-ai.ru").key=="RU осн.","DNS-AI main resolvers declared RU, not exact physical location");
    auto local=local_dns_peer_region({{"8.8.8.8","US"},{"1.1.1.1","US"}},"2026-12-29T00:00:00Z");require(local.kind==R::by_ip&&local.key=="US по IP"&&local.detail.find("8.8.8.8")!=std::string::npos,"Synthetic local DB country agreement tagged IP only");
    require(local_dns_peer_region({{"8.8.8.8","US"},{"1.1.1.1","AU"}},"now").kind==R::unknown&&local_dns_peer_region({{"8.8.8.8","ZZ"}},"now").kind==R::unknown&&local_dns_peer_region({{"127.0.0.1","RU"}},"now").kind==R::unknown&&local_dns_peer_region({},"now").kind==R::unknown,"Conflicting, missing or private peer geolocation unknown");
    using M=DnsProviderMark;
    const std::pair<std::string_view,M> marks[]={{"dns-ai",M::ai},{"geohide-eu",M::geohide},{"geohide-us",M::geohide},{"comss-one",M::comss},{"xbox-dns",M::xbox},{"malw-link",M::malw},{"malw-link-cloudflare",M::malw},{"bezmezhau",M::bezmezhau},{"geodema",M::geodema},{"webshift",M::webshift},{"magicdns-ru",M::magic},{"magicdns",M::magic},{"magicdns-alt",M::magic},{"dagami",M::dagami},{"dagami-test",M::dagami}};
    std::set<M> families;for(auto [id,mark]:marks){require(dns_provider_mark(id)==mark,"Known DNS provider family mark");families.insert(mark);}require(families.size()==10,"Ten distinct real provider families");
    require(dns_provider_mark("geohide")==M::geohide&&dns_provider_mark("comss.one")==M::comss,"Explicit provider aliases");require(dns_provider_mark("")==M::unknown&&dns_provider_mark("user-custom")==M::unknown&&dns_provider_mark("magicdns-fake")==M::unknown,"Unknown DNS neutral mark");
    for(auto host:{"127.0.0.1","127.255.0.2","::1","0:0:0:0:0:0:0:1"})require(is_loopback_literal(host),"loopback literal");
    for(auto host:{"localhost","127.0.0.1.example","192.168.1.1","::ffff:127.0.0.1","::2","example.test"})require(!is_loopback_literal(host),"non-loopback rejected");
    auto plan=BatchPlan::parse_loopback("# owned fixture\nhttp://127.0.0.1:8000/200\nhttp://127.0.0.1:8000/403\nhttp://127.0.0.1:8000/200\nhttps://[::1]/");
    require(plan.targets.size()==3,"duplicates removed without network");
    rejects([]{BatchPlan::parse_loopback("http://example.test/");},"public batch blocked");
    rejects([]{BatchPlan::parse_loopback("http://localhost/");},"DNS alias not accepted in literal-only batch");
    rejects([]{BatchPlan::parse_loopback("http://127.0.0.1/\nhttp://192.168.1.1/");},"whole plan rejected before any request");
    rejects([]{BatchPlan::parse_loopback("");},"empty plan");
    std::string many;for(int i=0;i<33;++i)many+="http://127.0.0.1/"+std::to_string(i)+"\n";rejects([&]{BatchPlan::parse_loopback(many);},"target budget");
    std::size_t callbacks=0;
    auto result=run_batch(plan,[](const Url& u,const SiteRule&,std::stop_token,int budget){if(budget<=0)throw std::runtime_error("budget");return probe_result(u);},{},[&](const BatchOutcome& p){++callbacks;require(p.aggregate.units_done==p.children.size(),"measured progress");});
    require(callbacks==3&&result.children.size()==3,"all fixture targets handled");
    require(result.aggregate.state==TaskState::completed&&result.aggregate.result=="partial_failure","measurement completion differs from rule success");
    require(result.aggregate.units_done==3&&result.aggregate.units_total==3,"batch counters");
    std::stop_source cancelled;cancelled.request_stop();int called=0;
    auto stopped=run_batch(plan,[&](const Url& u,const SiteRule&,std::stop_token,int){++called;return probe_result(u);},cancelled.get_token());
    require(called==0&&stopped.aggregate.state==TaskState::cancelled,"no network after early cancel");
    std::stop_source midway;
    stopped=run_batch(plan,[&](const Url& u,const SiteRule&,std::stop_token,int){midway.request_stop();return probe_result(u);},midway.get_token());
    require(stopped.children.size()==1&&stopped.aggregate.units_done==1&&stopped.aggregate.state==TaskState::cancelled,"partial result retained after cancel");
    auto exceptions=run_batch(plan,[](const Url&,const SiteRule&,std::stop_token,int)->Report{throw std::runtime_error("TEST_SECRET_EXCEPTION");});
    require(exceptions.aggregate.result=="partial_failure"&&report_text(exceptions.aggregate).find("TEST_SECRET")==std::string::npos,"probe errors do not leak exception text");
    auto budget=plan;budget.total_budget_ms=100;
    auto expired=run_batch(budget,[](const Url& u,const SiteRule&,std::stop_token,int){std::this_thread::sleep_for(std::chrono::milliseconds(110));return probe_result(u);});
    require(expired.children.size()==1&&expired.aggregate.result=="budget_exhausted","global batch budget stops further requests");

    Directory batchdir;
    {
        Store store(batchdir.path);auto p=result.aggregate;p.state=TaskState::running;store.save_batch(p,result.children);
        require(store.children(p.id).size()==3,"child reports persisted");const auto batch_summary=store.summary();require(batch_summary.report_rows==4&&batch_summary.root_reports==1&&batch_summary.final_reports==0&&batch_summary.batch_children==3&&batch_summary.report_payload_bytes>0,"Actual root/batch/payload counts");
        auto childid=result.children.front().id;
        auto copy=result.children;for(auto& c:copy)c.id=0;
        store.save_batch(p,copy);require(copy.front().id==childid&&store.children(p.id).size()==3,"checkpoint upsert is idempotent by parent and index");
        require(!store.clear_report(p.id)&&!store.clear_report(childid),"running group protects parent and children");
        auto before=store.reports().size();auto broken=copy;broken[0].batch_index=0;
        rejects([&]{store.save_batch(p,broken);},"invalid batch transaction rejected");
        require(store.reports().size()==before,"failed checkpoint leaves history intact");
        require(store.reports(100,0,ReportList::final_top).empty(),"running batch and its child reports excluded from final listing");
        p.state=TaskState::completed;store.save_batch(p,copy);
        require(store.report(childid)->parent_id==p.id,"parent linkage retained");
        require(store.clear_report(p.id)&&store.reports().empty(),"addressed group removal");
    }
    Json backup={{"format","ContourScopeProBackup"},{"schemaVersion",14},{"secretsIncluded",false},
        {"database",{{"projects",Json::array({{{"name","Site"},{"type","SEO"},{"target","https://user:TEST_SECRET_PASSWORD@example.test/token/TEST_SECRET_PATH?token=TEST_SECRET_QUERY"},{"notes","TEST_SECRET_NOTES"},{"pinned",true}},
                                              {{"name","token=TEST_SECRET_NAME"},{"target","vless://TEST_SECRET_PROFILE"},{"type","unknown"}}})},
                     {"audits",Json::array({{{"target","https://example.test/path?key=TEST_SECRET_QUERY"},{"timestamp",1700000000000LL},{"durationMs",42},{"httpCode",403},{"html","TEST_SECRET_BODY"},{"error","TEST_SECRET_ERROR"}}})},
                     {"connectionProfiles",Json::array({{{"password","TEST_SECRET_PROFILE_PASSWORD"}}})}}},
        {"preferences",{{"token","TEST_SECRET_PREFERENCE"}}}};
    auto import=prepare_android_import(backup.dump());
    require(import.projects.size()==2&&import.reports.size()==1,"supported v14 sections projected");
    std::string projected;for(auto& p:import.projects)projected+=p.payload+p.source_key;for(auto& r:import.reports)projected+=Json(r).dump();
    require(projected.find("TEST_SECRET")==std::string::npos,"credential, query, path, body, notes and profile data excluded");
    require(import.reports[0].result=="imported_history"&&import.reports[0].facts[0].state=="historical","history never pretends to be a Windows measurement");
    require(import.projects[1].name=="Проект Android","suspicious free-form name omitted");
    auto invalid=backup;invalid["secretsIncluded"]=true;rejects([&]{prepare_android_import(invalid.dump());},"secret-including backup blocked");
    invalid=backup;invalid["database"]["projects"][0]["pinned"]="true";rejects([&]{prepare_android_import(invalid.dump());},"strict boolean validation");
    invalid=backup;invalid["database"]["audits"][0]["httpCode"]=700;rejects([&]{prepare_android_import(invalid.dump());},"invalid historical HTTP code");
    invalid=backup;invalid["database"]["audits"][0]["timestamp"]=1.5;rejects([&]{prepare_android_import(invalid.dump());},"strict timestamp validation");

    Directory importdir;
    {
        Store store(importdir.path);store.add_project("Existing local project");auto receipt=store.import_android(import);
        require(receipt.projects_added==2&&receipt.reports_added==1,"transaction imports both supported sections");
        auto repeat=store.import_android(import);
        require(repeat.projects_added==0&&repeat.reports_added==0&&repeat.duplicates==3,"repeat import is idempotent");
        require(store.projects().size()==3,"existing project preserved");const auto summary=store.summary();require(summary.projects==3&&summary.local_projects==1&&summary.imported_projects==2&&summary.report_rows==1&&summary.root_reports==1&&summary.final_reports==1&&summary.batch_children==0&&summary.imported_reports==1&&summary.report_payload_bytes>0&&summary.project_payload_bytes>0,"Actual local/imported metadata/report summary");require(store.project_count("Existing")==1&&store.project_count("missing fixture")==0&&store.project_count()==3,"Exact project count/search pagination");const auto entries=store.projects();auto local=store.project_metadata(entries.front().first);require(local&&local->origin=="Windows"&&local->payload_bytes==0,"Local project metadata is not imported size");auto exported=store.project_export(entries[1].first);require(exported["origin"]=="Android"&&exported["metadata"]["target"]=="https://example.test/"&&exported.dump().find("TEST_SECRET")==std::string::npos&&!exported.contains("source_key"),"Redacted project-only export");auto hostile=sanitize_project_metadata_export("ghp_TEST_SECRET",Json{{"type","SEO"},{"target","https://u:TEST_SECRET@example.test/private?token=TEST_SECRET"},{"credential","TEST_SECRET"},{"notes","TEST_SECRET"}});require(hostile.dump().find("TEST_SECRET")==std::string::npos&&!hostile.contains("notes")&&!hostile.contains("credential"),"Export allow-list and URL scrub");auto visible=sanitize_project_metadata_export("Internal customer label",Json{{"type","SEO"},{"target","https://tenant-sensitive.example.test/private?token=TEST_SECRET"}});require(visible["name"]=="Internal customer label"&&visible["target"]=="https://tenant-sensitive.example.test/"&&visible.dump().find("TEST_SECRET")==std::string::npos,"Sensitive user-chosen label/origin retained for explicit preview, never raw path/token");
        auto changed=import;changed.projects[0].source_key+=":new";changed.reports[0].source_key+=":new";
        sqlite3* db=nullptr;auto name=(importdir.path/"contour.sqlite3").string();sqlite3_open(name.c_str(),&db);
        sql(db,"CREATE TRIGGER reject_import BEFORE INSERT ON reports BEGIN SELECT RAISE(ABORT,'forced rollback'); END;");
        rejects([&]{store.import_android(changed);},"storage fault aborts import transaction");
        require(store.projects().size()==3&&store.reports().size()==1,"project addition rolled back with failed audit");
        require(store.reports(100,0,ReportList::final_top).size()==1,"final history includes saved single report");
        require(store.project_name(store.projects().front().first)==std::optional<std::string>(store.projects().front().second),"project name returned from saved row");
        sql(db,"DROP TRIGGER reject_import");sqlite3_close(db);
        auto file=importdir.path/"safe-snapshot.sqlite3";store.backup(file);std::ifstream f(file,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(f)),{});
        require(bytes.find("TEST_SECRET")==std::string::npos,"SQLite snapshot contains no excluded secret fields");
    }
    {Store readonly(importdir.path,true);rejects([&]{readonly.import_android(import);},"read-only import blocked");}

    Directory legacydir;
    {
        sqlite3* db=nullptr;auto name=(legacydir.path/"contour.sqlite3").string();sqlite3_open(name.c_str(),&db);
        sql(db,"CREATE TABLE reports(id INTEGER PRIMARY KEY,state TEXT NOT NULL,payload TEXT NOT NULL);CREATE TABLE projects(id INTEGER PRIMARY KEY,name TEXT NOT NULL);CREATE TABLE settings(key TEXT PRIMARY KEY,value TEXT NOT NULL);INSERT INTO projects(name) VALUES('Legacy');INSERT INTO settings VALUES('theme','dark');PRAGMA user_version=1;");sqlite3_close(db);
    }
    {Store legacy(legacydir.path);require(legacy.projects().size()==1&&legacy.get("theme")=="dark","schema1 migration preserves data");}
    std::size_t copies=0;for(auto& item:std::filesystem::directory_iterator(legacydir.path))if(item.path().filename().string().starts_with("contour-before-schema2-"))++copies;
    require(copies==1,"legacy database copied before schema upgrade");
    Directory recovery;
    std::int64_t active=0;
    {Store store(recovery.path);Report r;r.title="Old active";r.state=TaskState::running;store.save(r);active=r.id;for(int i=0;i<1001;++i){Report done;done.title="History";done.state=TaskState::completed;store.save(done);}}
    {Store store(recovery.path);require(store.report(active)->state==TaskState::interrupted,"recovery finds unfinished task beyond first 1000 history rows");require(store.reports(100,1000).size()==2,"history pagination");rejects([&]{store.reports(1001);},"history page budget");}
    std::cout<<"PASS "<<checks<<" parity checks: batch, durable history, migration, sanitized Android v14 import and rollback\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<"\n";return 1;}
}
