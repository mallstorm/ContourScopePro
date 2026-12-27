#include "loopback.hpp"
#include "contour/site_watch_win.hpp"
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
 std::cout<<"PASS real Windows monitor HTTP, hash, rules, redirect and cancellation\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
