#include "contour/camera_live_ticket.hpp"
#include "contour/domain.hpp"
#include "contour/store.hpp"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>
#include <cmath>
#include <stdexcept>
using namespace contour;
namespace {
int checks=0;
void require(bool v,const std::string& label){++checks;if(!v)throw std::runtime_error(label);}
template<class F>void rejects(F f,const std::string& label){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}require(rejected,label);}
}
int main() {
 try {
    std::ifstream input(std::filesystem::path(FIXTURES_PATH)/"site-rules.json");Json fixtures;input>>fixtures;
    for(auto& f:fixtures["cases"]) {
        auto rule=SiteRule::parse(f["expected"],f["marker"]);
        require(status_name(rule.evaluate(f["code"],f["body"],f["read"]))==f["result"].get<std::string>(),"Android site rule fixture");
    }
    for(auto code:{"099","300","0200","+204","20x","٢٠٠"}) rejects([&]{SiteRule::parse(code,"");},"reject expected code");
    rejects([]{SiteRule::parse("","bad\nmarker");},"marker controls");
    rejects([]{SiteRule::parse("",std::string(161,'x'));},"marker limit");
    auto subnet=Subnet4::parse("192.168.1.5/24");
    require(subnet.cidr()=="192.168.1.0/24","network normalization");
    require(Subnet4::text(subnet.broadcast())=="192.168.1.255","broadcast");
    require(subnet.usable()==254&&subnet.total()==256,"host count");
    require(Subnet4::parse("0.0.0.0/0").total()==4294967296ULL,"IPv4 /0 overflow");
    require(Subnet4::parse("10.0.0.4/31").usable()==2,"RFC3021");
    require(Subnet4::parse("10.0.0.4/32").first()==Subnet4::parse("10.0.0.4/32").last(),"host /32");
    require(Subnet4::parse("10.0.0.5 255.255.255.0").prefix==24,"netmask");
    require(Subnet4::parse("10.0.0.5 0.0.0.255").prefix==24,"wildcard");
    for(auto text:{"256.0.0.1","1.2.3","1.2.3.4/33","1.2.3.4/255.0.255.0","1.2.3.4/24 extra"})
        rejects([&]{Subnet4::parse(text);},"invalid subnet");
    require(Subnet4::parse("0.0.0.0/0").split(32).size()==1024,"bounded split");
    auto allocations=vlsm(Subnet4::parse("192.0.2.0/24"),{{"a",20},{"b",70},{"c",4},{"too large",500}});
    require(allocations[0].network&&allocations[0].network->cidr()=="192.0.2.128/27","VLSM allocation order");
    require(allocations[1].network&&allocations[1].network->cidr()=="192.0.2.0/25","VLSM large first");
    require(!allocations[3].network,"VLSM overflow refused");
    const auto v6=Subnet6::parse("2001:db8:1::42/64");
    require(Subnet6::text(v6.network)=="2001:db8:1::","IPv6 network");
    require(Subnet6::text(v6.last)=="2001:db8:1:0:ffff:ffff:ffff:ffff","IPv6 last");
    require(v6.count()=="18446744073709551616","IPv6 count");
    require(Subnet6::parse("::/0").count()=="340282366920938463463374607431768211456","IPv6 /0");
    require(Subnet6::text(Subnet6::parse("::ffff:192.0.2.1").address)=="::ffff:c000:201","IPv4-mapped literal");
    require(Subnet6::text(Subnet6::parse("::").address)=="::","all zero");
    for(auto text:{"::::","1:2:3","1::2::3","::/129","fe80::1%3","1:2:3:4:5:6:7:8:"})rejects([&]{Subnet6::parse(text);},"invalid IPv6");
    auto angles=dish_angles(0,0,0);require(!angles.azimuth&&std::abs(angles.elevation-90)<1e-9,"satellite zenith");
    auto pole=dish_angles(90,0,0);require(!pole.azimuth,"pole azimuth undefined");
    rejects([]{dish_angles(NAN,0,0);},"non-finite coordinate");
    require(Url::parse("https://EXAMPLE.test/a?q=x#fragment").string()=="https://example.test/a?q=x","URL canonical");
    require(Url::parse("http://[::1]:8123").port==8123,"IPv6 URL");
    for(auto s:{"file:///c:/test","http://user:pass@host/","http://host:","https://x/\r\nX:y","http://x\\@y","https://host:65536","https://a b/"})
        rejects([&]{Url::parse(s);},"unsafe URL");
    require(redact_url("https://user:secret@host/token?key=secret").find("secret")==std::string::npos,"URL secret redaction");
    require(html_escape("<script>&")=="&lt;script&gt;&amp;","HTML escaping");
    require(tools().size()==28,"28 Android tool entries");
    require(tool_page("crawl")=="seo"&&tool_page("metrics")=="search-metrics"&&tool_page("ipdb")=="dbip"&&tool_page("sources")=="tool:channels"&&tool_page("streamcheck")=="stream-check"&&tool_page("tvlan")=="tv-multicast"&&tool_page("tvmask")=="media-mask"&&tool_page("connections")=="tool:connections"&&tool_page("profile-scan")=="profile-scan","implemented catalog entries resolve to canonical shared screens");
    require(tool_state_label("available")=="Доступно"&&tool_state_label("partial")=="Частично"&&tool_state_label("unavailable")=="Недоступно","localized catalog labels");
    for(const auto& tool:tools())if(tool.id=="crawl"||tool.id=="metrics"||tool.id=="connections"||tool.id=="sources"||tool.id=="streamcheck"||tool.id=="tvlan"||tool.id=="tvmask"||tool.id=="ipdb"||tool.id=="external"||tool.id=="routers")require(tool.state!="unavailable","implemented functions no longer claim unavailable");
    Json backup={{"format","ContourScopeProBackup"},{"schemaVersion",14},{"database",{{"projects",Json::array({{{"name","Home"}}})}}},{"secretsIncluded",false}};
    require(preview_android_backup(backup.dump()).sections.size()==1,"backup preview");
    backup["schemaVersion"]=15;rejects([&]{preview_android_backup(backup.dump());},"future backup blocked");
    rejects([]{preview_android_backup("{");},"corrupt JSON");
    backup["schemaVersion"]=14;backup["database"]["projects"]=Json::array({"invalid row"});rejects([&]{preview_android_backup(backup.dump());},"typed rows before restore");
    backup["database"]["projects"]=Json::array();backup["database"]["scans"]=Json::array({{{"openResults",Json::array({12})}}});rejects([&]{preview_android_backup(backup.dump());},"typed nested rows");
    std::string nested(70,'[');nested+="0";nested+=std::string(70,']');rejects([&]{preview_android_backup(nested);},"import nesting budget");
    auto dir=std::filesystem::temp_directory_path()/("contour-domain-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    {
        Store s(dir);Report r;r.title="Test";r.target="http://127.0.0.1/";r.started=utc_now();r.state=TaskState::running;s.save(r);
        require(r.id>0,"report persisted");s.set("theme","dark");s.add_project("Home");
        {Store same_process_background(dir,false,false);same_process_background.set("source-cache-fixture","owned");require(same_process_background.report(r.id)->state==TaskState::running&&s.report(r.id)->state==TaskState::running,"Background source cache connection interrupted a live report");}
        s.set("system-route-pending-v1","1");require(Store::persist_route_recovery_baseline(dir,"owned-recovery-fixture")&&s.get("system-route-recovery-v1")=="owned-recovery-fixture"&&s.report(r.id)->state==TaskState::running,"durable receipt does not interrupt current report");s.set("system-route-pending-v1","0");require(!Store::persist_route_recovery_baseline(dir,"unapproved")&&s.get("system-route-recovery-v1")=="owned-recovery-fixture","receipt cannot modify absent pending marker");
    }
    {
        Store s(dir);auto r=s.reports();
        require(r.size()==1&&r[0].state==TaskState::interrupted,"crashed task is interrupted");
        require(s.get("theme")=="dark"&&s.projects().size()==1,"settings and projects persisted");
        auto found=s.projects(50,0,"home");require(found.size()==1&&found[0].second=="Home"&&s.project_origin(found[0].first)=="Windows","project search and local origin");require(s.projects(50,0,"nonexistent").empty()&&s.projects(50,0,"%").empty()&&s.projects(50,0,"\x27 OR 1=1").empty(),"project search uses literal bound parameter");
        auto path=dir/"snapshot.sqlite3";s.backup(path);require(std::filesystem::file_size(path)>0,"consistent backup");
        rejects([&]{s.backup(path);},"backup never overwrites");
        s.clear_report(r[0].id);require(s.reports().empty(),"addressed deletion");
        Report html;html.title="<script>alert(1)</script>";html.target="https://host/token?secret=x";
        require(report_html(html).find("<script>")==std::string::npos,"report active HTML is escaped");
        require(report_html(html).find("secret=x")==std::string::npos,"export drops query/path secrets");
        html.facts.push_back({"Trace","hop","192.168.92.13",4});html.facts.push_back({"Ping","ok","10.1.2.3",3});
        require(report_html(html).find("192.168.92.13")==std::string::npos&&report_html(html).find("10.1.2.3")==std::string::npos,"ICMP local endpoints redacted");
        require(page_status(451)==PageStatus::access_denied,"HTTP 451 is an HTTP access denial");
        Report diagnosis;diagnosis.state=TaskState::failed;diagnosis.facts={{"DNS","error","fixture",0}};
        require(blocking_conclusion(diagnosis).find("DNS")!=std::string::npos,"DNS stage assessment");
        Report duration_fixture;duration_fixture.facts={{"DNS","ok","",4},{"TCP","ok","",0},{"TLS","not_applicable","",0},{"HTTP","response","",12},{"HTTP","response","",8},{"HTTP","error","Plain WinHttpSendRequest failed",9},{"TLS/HTTP","error","",17},{"DNS","ok","",-1}};const auto times=diagnostic_timings(duration_fixture);require(times[0].samples==1&&times[0].elapsed_ms==4&&times[1].samples==1&&times[1].elapsed_ms==0&&times[2].samples==0&&times[3].samples==3&&times[3].elapsed_ms==29&&times[3].failed==1&&times[4].samples==1&&times[4].failed==1&&times[4].elapsed_ms==17,"Diagnostic timing facts/zero/redirect/mixed error scope");duration_fixture.result="imported_history";require(diagnostic_timings(duration_fixture)[0].samples==0,"Imported history timing was treated as native");
        std::stop_source report_stop,watch_stop;const TaskRunIdentity active_report{TaskWorkKind::report,"17",4},active_watch{TaskWorkKind::watch,"http://owned/",8};require(!stop_matching_job(active_report,{TaskWorkKind::report,"17",3},report_stop)&&!stop_matching_job(active_report,active_watch,report_stop)&&!report_stop.stop_requested(),"Stale/unrelated action stopped report");require(stop_matching_job(active_report,active_report,report_stop)&&report_stop.stop_requested()&&!watch_stop.stop_requested(),"Exact report cancellation affected independent watch");
        CameraLiveTicket camera_ticket(100);std::stop_source camera_owner,second_report;
        require(camera_ticket.begin_auth(100)&&camera_ticket.finish_auth(100),"Independent camera active ticket");
        require(!stop_matching_job(active_report,{TaskWorkKind::report,"17",3},second_report)&&!second_report.stop_requested()&&camera_ticket.valid(101)&&!camera_owner.stop_requested(),"Stale report action must not affect camera owner");
        require(stop_matching_job(active_report,active_report,second_report)&&second_report.stop_requested()&&camera_ticket.valid(101)&&!camera_owner.stop_requested(),"Exact unrelated report stop must not affect camera owner");
        camera_ticket.revoke();camera_owner.request_stop();require(!camera_ticket.valid(101)&&camera_owner.stop_requested(),"Explicit camera owner stop remains scoped");
        // Real independently running jthreads, no synthesized result or network.
        std::atomic_bool first_stopped=false,other_stopped=false,replacement_stopped=false;
        auto until_stop=[](std::stop_token stop,std::atomic_bool& seen){while(!stop.stop_requested())std::this_thread::sleep_for(std::chrono::milliseconds(1));seen=true;};
        std::jthread first([&](std::stop_token stop){until_stop(stop,first_stopped);}),other([&](std::stop_token stop){until_stop(stop,other_stopped);});
        const auto old_first=first.get_stop_token(),other_ticket=other.get_stop_token();
        require(!stop_matching_operation({},first.get_stop_source())&&!stop_matching_operation(other_ticket,first.get_stop_source())&&!first.get_stop_token().stop_requested(),"Invalid/unrelated worker ticket cancelled an operation");
        require(stop_matching_operation(old_first,first.get_stop_source())&&!stop_matching_operation(old_first,first.get_stop_source()),"Exact worker ticket did not stop exactly once");
        first.join();require(first_stopped.load()&&!other_stopped.load()&&!other.get_stop_token().stop_requested(),"Exact operation stop affected concurrent worker");
        first=std::jthread([&](std::stop_token stop){until_stop(stop,replacement_stopped);});const auto replacement_ticket=first.get_stop_token();
        require(!stop_matching_operation(old_first,first.get_stop_source())&&!first.get_stop_token().stop_requested(),"Stale operation ticket cancelled replacement generation");
        require(stop_matching_operation(replacement_ticket,first.get_stop_source())&&stop_matching_operation(other_ticket,other.get_stop_source()),"Exact replacement/concurrent operation tickets did not stop");
        first.join();other.join();require(replacement_stopped.load()&&other_stopped.load(),"Actual replacement/concurrent workers did not finish");std::cout<<"PASS actual separate jthreads exact stop-state identity, unrelated and stale generation rejected, independent workers complete\n";
        // A worker has already produced its result but UI publication has not
        // happened. Stopping the exact queued operation must prevent commit.
        std::atomic_bool queued=false,independent_queued=false;
        s.set("owned-queued-strategy","7");s.set("owned-queued-rating","13");s.set("owned-queued-unrelated","prior");
        std::jthread completed([&](std::stop_token){queued=true;}),independent([&](std::stop_token){independent_queued=true;});
        const auto completed_ticket=completed.get_stop_token(),independent_ticket=independent.get_stop_token();completed.join();independent.join();
        require(queued.load()&&independent_queued.load()&&operation_completion_current(completed_ticket,completed.get_stop_token()),"Uncancelled queued result gate failed");
        require(stop_matching_operation(completed_ticket,completed.get_stop_source()),"Exact late queued stop was not accepted");
        if(operation_completion_current(completed_ticket,completed.get_stop_token())){s.set("owned-queued-strategy","11");s.set("owned-queued-rating","99");}
        require(s.get("owned-queued-strategy")=="7"&&s.get("owned-queued-rating")=="13"&&s.get("owned-queued-unrelated")=="prior"&&!operation_completion_current(completed_ticket,independent.get_stop_token())&&operation_completion_current(independent_ticket,independent.get_stop_token()),"Late stopped result published or affected independent queued result");
        if(operation_completion_current(independent_ticket,independent.get_stop_token()))s.set("owned-queued-independent","accepted");require(s.get("owned-queued-independent")=="accepted"&&s.get("owned-queued-unrelated")=="prior","Independent completion was not eligible for actual Store commit");
        std::jthread replacement([&](std::stop_token){});const auto new_ticket=replacement.get_stop_token();replacement.join();
        require(!operation_completion_current(completed_ticket,new_ticket)&&!operation_completion_current({},new_ticket)&&operation_completion_current(new_ticket,replacement.get_stop_token()),"Stale/missing completion ticket accepted or current ticket rejected");
        std::cout<<"PASS actual queued worker completion rejects late exact stop and stale generation, owned Store values unchanged and independent commit retained\n";
        Report replay;replay.id=7;replay.state=TaskState::completed;replay.title="Диагностика блокировок";replay.target=redact_url("https://example.com/private?token=abc");require(task_replay(replay).kind==TaskReplayKind::blocking&&task_replay(replay).origin=="https://example.com","Report replay reconstructed hidden path");replay.target="http://private.onion/[path redacted]";require(task_replay(replay).kind==TaskReplayKind::unsupported,"Private report replay accepted");replay.title="Локальная диагностика";replay.target="local://adapters";require(task_replay(replay).kind==TaskReplayKind::local,"Local replay unavailable");replay.result="imported_history";require(task_replay(replay).kind==TaskReplayKind::unsupported,"Imported report replay accepted");replay.result="snmp_scoped_read";replay.title="SNMP · локальная ветка";replay.target="local://snmp-live";require(task_replay(replay).kind==TaskReplayKind::unsupported,"Scoped SNMP report must never replay");
        diagnosis.facts.push_back({"DNS Reference","answered","fixture",1});require(blocking_conclusion(diagnosis).find("расхождение")!=std::string::npos,"reference DNS comparison without attribution");
        diagnosis.facts={{"DNS","ok","fixture",1},{"TLS/HTTP","error","certificate validation failed",2}};
        require(blocking_conclusion(diagnosis).find("сертификата")!=std::string::npos,"TLS cert assessment");
        diagnosis.state=TaskState::completed;diagnosis.facts.clear();diagnosis.result="access_denied";
        require(blocking_conclusion(diagnosis).find("451")!=std::string::npos,"HTTP restriction assessment");
        diagnosis.result="success";require(blocking_conclusion(diagnosis).find("не гарантирует")!=std::string::npos,"No service availability overclaim");

    }
    {
        Store read(dir,true);require(read.readonly(),"read-only viewer");
        rejects([&]{read.add_project("fail");},"read-only writes blocked");
    }
    {
        std::atomic<int> failed=0;
        std::vector<std::thread> writers;
        for(int i=0;i<4;++i)writers.emplace_back([&,i]{try{Store store(dir);for(int j=0;j<20;++j)store.add_project("writer-"+std::to_string(i)+"-"+std::to_string(j));}catch(...){++failed;}});
        for(auto& thread:writers)thread.join();
        require(failed==0,"concurrent writers obey SQLite locking");Store s(dir);require(s.projects().size()==81,"concurrent inserts preserved");
        AndroidImportPlan plan;plan.projects.push_back({"Imported project","owned-reference-project","{\"name\":\"Imported project\"}"});auto receipt=s.import_android(plan);auto imported=s.projects(50,0,"Imported");require(receipt.projects_added==1&&imported.size()==1&&s.project_origin(imported[0].first)=="Android","imported project origin remains actual metadata");
    }
    std::filesystem::remove_all(dir);
    std::cout<<"PASS "<<checks<<" domain/store checks; Android site-rule fixtures included\n";return 0;
 } catch(const std::exception& e) {std::cerr<<"FAIL after "<<checks<<" checks: "<<e.what()<<"\n";return 1;}
}
