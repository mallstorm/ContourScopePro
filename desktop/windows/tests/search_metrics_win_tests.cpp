#include "contour/search_metrics_win.hpp"
#include <iostream>
using namespace contour;
int main(int argc,char** argv){try{
 if(argc!=3)throw std::runtime_error("Owned TLS fixture and expected state required");auto origin=Url::parse(argv[1]);std::string mode=argv[2];
 auto fetch=[&](const MetricRequest& q,std::string_view credential,std::stop_token stop){return fixture_metrics_request(q,credential,origin,stop);};
 auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
 auto run=[&](SearchMetricKind kind,const char* target,const char* secret){return query_search_metrics(kind,target,secret,"owned TLS fixture",fetch);};
 auto psi=run(SearchMetricKind::pagespeed_mobile,"https://example.com/","FixtureKey");
 if(mode=="reject"){check(psi.state==TaskState::failed,"untrusted TLS accepted");std::cout<<"PASS metrics rejects untrusted certificate\n";return 0;}
 check(mode=="success"&&psi.state==TaskState::completed&&psi.result=="metrics_observed","PageSpeed native request failed");
 auto gsc=run(SearchMetricKind::search_console,"sc-domain:example.com","FixtureToken");check(gsc.state==TaskState::completed&&gsc.result=="metrics_observed","GSC native POST/Bearer failed");
 auto ya=run(SearchMetricKind::yandex,"https://example.com","FixtureToken");check(ya.state==TaskState::completed&&ya.result=="metrics_observed","Yandex native OAuth chain failed");
 auto redirect=run(SearchMetricKind::pagespeed_mobile,"https://redirect.example.com","FixtureKey");check(redirect.state==TaskState::failed,"redirect followed");
 auto wrong=run(SearchMetricKind::pagespeed_mobile,"https://wrong-mime.example.com","FixtureKey");check(wrong.state==TaskState::failed,"wrong MIME accepted");
 auto malformed=run(SearchMetricKind::pagespeed_mobile,"https://malformed.example.com","FixtureKey");check(malformed.state==TaskState::failed,"malformed JSON accepted");
 std::stop_source stop;stop.request_stop();auto cancelled=query_search_metrics(SearchMetricKind::pagespeed_mobile,"https://example.com/","FixtureKey","fixture",fetch,stop.get_token());check(cancelled.state==TaskState::cancelled,"pre-cancel ignored");
 std::cout<<"PASS actual local TLS PageSpeed header, GSC POST, Yandex OAuth, redirect and MIME/JSON rejection\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
