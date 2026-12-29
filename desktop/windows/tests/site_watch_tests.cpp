#include "contour/site_watch.hpp"
#include "contour/seo.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
 SiteWatch w;w.target=validate_watch_target("https://example.com/");w.rule=SiteRule::parse("200","ready");w.interval_minutes=15;w.watch_content=true;
 auto now=1800000000LL;
 check(next_site_watch({w},now)==0,"new site due");
 w.last_attempt=now;check(!next_site_watch({w},now+899)&&next_site_watch({w},now+900)==0,"15 min schedule");
 w.enabled=false;check(!next_site_watch({w},now+90000),"disabled never due");w.enabled=true;
 SiteWatch older=w;older.target="https://another.example.com/";older.last_attempt=now-1000;check(next_site_watch({w,older},now+900)==1,"oldest due first");
 reject([]{validate_watch_target("https://example.com/?password=abc");},"query secret rejected");reject([]{validate_watch_target("http://private.onion/");},"no private overlay DNS");
 auto sample=[&](PageStatus status,int code,std::string hash={},std::optional<int> cert={}){return WatchSample{now,code,status,100,cert,std::move(hash),""};};
 auto configuration=w;auto first=record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'a')));check(first.empty(),"first success no spam");check(same_watch_configuration(configuration,w),"Measurement history invalidated unchanged editor configuration");auto changed=w;changed.interval_minutes=60;check(!same_watch_configuration(changed,w),"Changed interval failed to invalidate editor");changed=w;changed.enabled=!w.enabled;check(!same_watch_configuration(changed,w),"Pause failed to invalidate stale editor");changed=w;changed.rule.marker="new";check(!same_watch_configuration(changed,w),"Changed rule failed to invalidate stale editor");
 auto fail=record_watch_sample(w,sample(PageStatus::access_denied,403));check(fail==std::vector<WatchNotice>{WatchNotice::unavailable},"down transition");
 check(record_watch_sample(w,sample(PageStatus::access_denied,403)).empty(),"repeated down silent");
 auto rec=record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'b'),5));check(rec==std::vector<WatchNotice>{WatchNotice::recovered,WatchNotice::certificate,WatchNotice::content_changed},"recovery + cert + hash");
 check(record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'b'),5)).empty(),"same-day certificate and unchanged content silent");
 now+=86400;auto newday=record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'b'),4));check(newday==std::vector<WatchNotice>{WatchNotice::certificate},"one certificate notice per day");
 for(int i=0;i<80;i++)record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'b'),4));
 check(w.history.size()==60&&w.last_content_hash==std::string(64,'b'),"history bounded");
 w.reset_baseline=true;check(record_watch_sample(w,sample(PageStatus::success,200,std::string(64,'b'))).empty()&&!w.reset_baseline,"edited rule resets comparison");
 auto saved=site_watches_from_json(site_watches_json({w}));check(saved.size()==1&&saved[0].history.size()==60&&saved[0].rule.marker=="ready"&&saved[0].last_content_hash==w.last_content_hash,"persist exact rule/history");
 reject([&]{site_watches_json({w,w});},"duplicate site rejected");reject([&]{auto invalid=w;invalid.interval_minutes=1;site_watches_json({invalid});},"minimum interval enforced");
 check(normalized_page_text("<html><script>old</script><div>ready &amp; good</div><!-- a --></html>",true)=="ready & good","static visible text");
 check(normalized_page_text("<html><script>new</script><div>ready \n &amp;   good</div><!-- b --></html>",true)=="ready & good","script and whitespace ignored");
 check(normalized_page_text("a \r\n b",false)=="a b","plain text normalized");
 std::cout<<n<<" monitoring schedule, persistence and notice checks passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
