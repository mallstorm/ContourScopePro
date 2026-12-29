#include "loopback.hpp"
#include "contour/site_watch_win.hpp"
#include "contour/platform.hpp"
#include <iostream>
using namespace contour;
int main(int argc,char** argv){try{
 auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
 if(argc==3){SiteWatch watch;watch.target=validate_watch_target(argv[1]);auto s=probe_site_watch(watch);check(s.has_value(),"TLS sample missing");
    if(std::string(argv[2])=="reject")check(s->verdict==PageStatus::no_http&&!s->cert_days,"untrusted TLS incorrectly accepted");
    else check(s->http_code==200&&s->verdict==PageStatus::success&&s->cert_days&&*s->cert_days<=2,"real certificate expiry not observed");
    std::cout<<"PASS native monitor TLS "<<argv[2]<<"\n";return 0;
 }
 check(argc==1,"Unexpected args");LoopbackFixture fixture;SiteWatch watch;watch.target=fixture.url("/200");watch.rule=SiteRule::parse("200","ready");watch.watch_content=true;
 auto s=probe_site_watch(watch);check(s&&s->http_code==200&&s->verdict==PageStatus::success&&s->content_hash=="4ed71a98bef6ef5e1da0226202099ad7452e7100b74dead905d078cf48a2269b"&&!s->cert_days,"real HTTP marker and content hash");
 auto hash=s->content_hash;watch.target=fixture.url("/redirect");s=probe_site_watch(watch);check(s&&s->verdict==PageStatus::success&&s->content_hash==hash,"same origin redirect actual hash");
 watch.target=fixture.url("/cross");auto before=fixture.requests.load();s=probe_site_watch(watch);check(s&&s->verdict==PageStatus::redirect&&fixture.requests==before+1,"cross-origin not followed");
 watch.target=fixture.url("/404");s=probe_site_watch(watch);check(s&&s->verdict==PageStatus::not_found&&s->http_code==404,"404 not mistaken for available");
 watch.target=fixture.url("/200");watch.rule=SiteRule::parse("201","ready");s=probe_site_watch(watch);check(s&&s->verdict==PageStatus::unexpected_code,"exact code rule");
 watch.rule=SiteRule::parse("200","other");s=probe_site_watch(watch);check(s&&s->verdict==PageStatus::marker_not_found,"actual marker mismatch");
 before=fixture.requests.load();std::stop_source stop;stop.request_stop();check(!probe_site_watch(watch,stop.get_token())&&fixture.requests==before,"pre-cancel no request");
 LoopbackFixture report_server,watch_server;ProbeOptions report_options;report_options.target=Url::parse(report_server.url("/slow"));report_options.timeout_ms=5000;report_options.total_timeout_ms=12000;SiteWatch concurrent;concurrent.target=watch_server.url("/slow");Report report;std::optional<WatchSample> independent;
 std::jthread report_job([&](std::stop_token token){report=diagnose(report_options,token);});std::jthread watch_job([&](std::stop_token token){independent=probe_site_watch(concurrent,token);});
 auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);while((report_server.requests.load()==0||watch_server.requests.load()==0)&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
 check(report_server.requests.load()>0&&watch_server.requests.load()>0,"Owned report and watch did not overlap");
 TaskRunIdentity report_id{TaskWorkKind::report,"17",4},watch_id{TaskWorkKind::watch,concurrent.target,8};
 check(!stop_matching_job(report_id,{TaskWorkKind::report,"17",3},report_job.get_stop_source())&&!stop_matching_job(watch_id,report_id,watch_job.get_stop_source())&&!report_job.get_stop_token().stop_requested()&&!watch_job.get_stop_token().stop_requested(),"Stale or other-kind action stopped an owned job");
 check(stop_matching_job(report_id,report_id,report_job.get_stop_source())&&!watch_job.get_stop_token().stop_requested(),"Report cancellation stopped independent watch");
 report_job.join();watch_job.join();check(report.state==TaskState::cancelled&&independent&&independent->http_code==200&&independent->verdict==PageStatus::success,"Cancelled report affected actual independent watch");
 LoopbackFixture second_report_server,second_watch_server;ProbeOptions second_options;second_options.target=Url::parse(second_report_server.url("/slow"));second_options.timeout_ms=5000;second_options.total_timeout_ms=12000;SiteWatch second_watch;second_watch.target=second_watch_server.url("/slow");Report second_report;std::optional<WatchSample> second_sample;
 std::jthread second_report_job([&](std::stop_token token){second_report=diagnose(second_options,token);});std::jthread second_watch_job([&](std::stop_token token){second_sample=probe_site_watch(second_watch,token);});deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);while((second_report_server.requests.load()==0||second_watch_server.requests.load()==0)&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
 check(second_report_server.requests.load()>0&&second_watch_server.requests.load()>0,"Second owned report and watch did not overlap");TaskRunIdentity second_watch_id{TaskWorkKind::watch,second_watch.target,10};
 check(stop_matching_job(second_watch_id,second_watch_id,second_watch_job.get_stop_source())&&!second_report_job.get_stop_token().stop_requested(),"Watch cancellation stopped independent report");second_watch_job.join();second_report_job.join();check(!second_sample&&second_report.state==TaskState::completed&&second_report.result=="success","Cancelled watch affected actual independent report");
 LoopbackFixture next_server;SiteWatch next_watch;next_watch.target=next_server.url("/slow");std::optional<WatchSample> next_sample;std::jthread next_job([&](std::stop_token token){next_sample=probe_site_watch(next_watch,token);});TaskRunIdentity newer{TaskWorkKind::watch,next_watch.target,9};
 check(!stop_matching_job(newer,{TaskWorkKind::watch,next_watch.target,8},next_job.get_stop_source())&&!next_job.get_stop_token().stop_requested(),"Stale action cancelled newer watch generation");
 check(stop_matching_job(newer,newer,next_job.get_stop_source()),"Exact new watch cancellation not applied");next_job.join();check(!next_sample,"Cancelled owned watch persisted a sample");
 std::cout<<"PASS actual concurrent owned report/watch cancellation isolation and stale generation\n";
 std::cout<<"PASS real Windows monitor HTTP, hash, rules, redirect and cancellation\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
