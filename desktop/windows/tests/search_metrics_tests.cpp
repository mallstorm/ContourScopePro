#include "contour/search_metrics.hpp"
#include <iostream>
using namespace contour;
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
 check(validate_metric_target(SearchMetricKind::search_console,"sc-domain:Example.COM")=="sc-domain:example.com","domain property");
 check(validate_metric_target(SearchMetricKind::yandex,"https://Example.COM/path")=="https://example.com/","Yandex exact origin");
 reject([]{validate_metric_target(SearchMetricKind::pagespeed_mobile,"http://127.0.0.1/");},"no loopback to Google");
 reject([]{validate_metric_target(SearchMetricKind::pagespeed_mobile,"https://x.local/");},"no local domain");
 reject([]{validate_metric_target(SearchMetricKind::pagespeed_mobile,"https://example.com/?secret=1");},"no secret URL query");
 reject([]{validate_metric_secret(SearchMetricKind::search_console,"x\r\nAuthorization:evil");},"no header injection");
 reject([]{validate_metric_secret(SearchMetricKind::yandex,"");},"no pretended token");
 check(metric_percent_encode("https://example.com/a")=="https%3A%2F%2Fexample.com%2Fa","exact API encoding");
 check(!valid_metric_request({Url::parse("https://evil.example.com/v4/user"),"GET","","OAuth"}),"no third-party credential delivery");
 unsigned calls=0;auto psi=query_search_metrics(SearchMetricKind::pagespeed_mobile,"https://example.com/","FixtureKey","test",[&](const MetricRequest& req,std::string_view secret,std::stop_token){
   ++calls;check(valid_metric_request(req)&&req.credential_header=="x-goog-api-key"&&req.endpoint.path.find("FixtureKey")==std::string::npos&&secret=="FixtureKey","PSI API key not URL");
   return MetricResponse{200,Json::parse(R"({"lighthouseResult":{"categories":{"performance":{"score":0.92},"seo":{"score":0.85}},"audits":{"largest-contentful-paint":{"numericValue":1234},"cumulative-layout-shift":{"numericValue":0.03}}},"loadingExperience":{"metrics":{"CUMULATIVE_LAYOUT_SHIFT_SCORE":{"percentile":1},"INTERACTION_TO_NEXT_PAINT":{"percentile":150}}}})")};
 });
 check(calls==1&&psi.state==TaskState::completed&&psi.result=="metrics_observed","PSI measured");
 bool cls=false,lab=false,missing=false;for(auto& fact:psi.facts){if(fact.stage=="CrUX · CLS"&&fact.detail=="0.010")cls=true;if(fact.stage=="Лаборатория · CLS"&&fact.detail=="0.030")lab=true;if(fact.stage=="CrUX · LCP"&&fact.state=="unavailable")missing=true;}check(cls&&lab&&missing,"field and laboratory distinct, no invented measurements");
 auto none=query_search_metrics(SearchMetricKind::search_console,"sc-domain:example.com","FixtureToken","test",[&](const MetricRequest& q,std::string_view s,std::stop_token){
   check(q.method=="POST"&&q.endpoint.path.find("sc-domain%3Aexample.com")!=std::string::npos&&s=="FixtureToken"&&q.credential_header=="Bearer","GSC endpoint and auth");auto b=Json::parse(q.body);check(b["dataState"]=="final"&&b["rowLimit"]==1&&b["type"]=="web","actual aggregate query");return MetricResponse{200,Json::object()};
 });check(none.result=="metrics_no_data"&&none.state==TaskState::completed,"empty rows do not become zero traffic");
 auto stats=query_search_metrics(SearchMetricKind::search_console,"https://example.com/","FixtureToken","test",[](const MetricRequest&,std::string_view,std::stop_token){return MetricResponse{200,Json::parse(R"({"rows":[{"clicks":0,"impressions":25,"ctr":0,"position":12.4}]})")};});
 check(stats.result=="metrics_observed","measured zero retained");
 calls=0;auto ya=query_search_metrics(SearchMetricKind::yandex,"https://example.com/","FixtureToken","test",[&](const MetricRequest& q,std::string_view secret,std::stop_token){
   ++calls;check(valid_metric_request(q)&&q.credential_header=="OAuth"&&secret=="FixtureToken","exact Yandex auth");
   if(calls==1)return MetricResponse{200,{{"user_id",42}}};
   if(calls==2)return MetricResponse{200,Json::parse(R"({"hosts":[{"host_id":"http:example.com:80","ascii_host_url":"http://example.com","verified":true},{"host_id":"https:example.com:443","ascii_host_url":"https://example.com","verified":true}]})")};
   check(q.endpoint.path.find("https%3Aexample.com%3A443")!=std::string::npos,"never choose wrong scheme");
   if(calls==3)return MetricResponse{200,{{"sqi",40},{"searchable_pages_count",16},{"excluded_pages_count",0},{"site_problems",{{"FATAL",0}}}}};
   return MetricResponse{200,Json::parse(R"({"points":[{"date":"2026-12-10T00:00:00,000+0300","value":40},{"date":"2026-10-01T00:00:00,000+0300","value":20}]})")};
 });check(calls==4&&ya.state==TaskState::completed&&ya.result=="metrics_observed","Yandex exact real fields");
 bool latest=false;for(auto& fact:ya.facts)if(fact.stage=="История ИКС"&&fact.detail=="2026-12-10 · 40")latest=true;check(latest,"latest date not array order");
 calls=0;auto bad=query_search_metrics(SearchMetricKind::yandex,"https://example.com/","FixtureToken","test",[&](const MetricRequest&,std::string_view,std::stop_token){++calls;if(calls==1)return MetricResponse{200,{{"user_id",42}}};return MetricResponse{200,Json::parse(R"({"hosts":[{"host_id":"foreign","ascii_host_url":"https://other.example.com","verified":true}]})")};});
 check(calls==2&&bad.state==TaskState::failed,"no wrong only-host fallback");
 auto denied=query_search_metrics(SearchMetricKind::search_console,"https://example.com/","FixtureToken","test",[](const MetricRequest&,std::string_view,std::stop_token){return MetricResponse{403,{{"error","token private"}}};});
 check(denied.state==TaskState::failed,"403 not success");for(auto& fact:denied.facts)check(fact.detail.find("token private")==std::string::npos,"no raw provider error");
 std::stop_source stop;stop.request_stop();calls=0;auto cancelled=query_search_metrics(SearchMetricKind::search_console,"https://example.com/","FixtureToken","test",[&](const MetricRequest&,std::string_view,std::stop_token){++calls;return MetricResponse{};},stop.get_token());check(calls==0&&cancelled.state==TaskState::cancelled,"cancel before API");
 std::cout<<n<<" search metrics/API routing checks passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
