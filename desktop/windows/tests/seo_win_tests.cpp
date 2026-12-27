#include "loopback.hpp"
#include "contour/seo_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){try{
 LoopbackFixture fixture;SeoCrawlOptions opts;opts.root=Url::parse(fixture.url("/seo"));opts.max_pages=10;opts.max_depth=2;
 auto r=crawl_site(opts);auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
 for(const auto& f:r.facts)std::cout<<f.stage<<" "<<f.state<<" "<<f.detail<<"\n";
 check(r.state==TaskState::completed&&r.units_done==4&&fixture.seo_forbidden==0&&fixture.requests==5,"owned real crawl, no denied or query request");
 bool broken=false,dups=false,blocked=false;for(const auto& f:r.facts){if(f.stage=="Итог · ссылки"&&f.detail.find("404/410: 1")!=std::string::npos)broken=true;if(f.stage=="Итог · SEO"&&f.detail.find("дубли Title: 2")!=std::string::npos)dups=true;if(f.stage=="robots.txt"&&f.state=="blocked")blocked=true;}
 check(broken&&dups&&blocked,"real broken links, duplicate titles and disallow");
 opts.max_pages=1;auto limited=crawl_site(opts);check(limited.state==TaskState::completed&&limited.result=="seo_crawl_limited"&&limited.units_done==1,"bounded page count");
 auto before=fixture.requests.load();std::stop_source stop;stop.request_stop();auto cancelled=crawl_site(opts,stop.get_token());check(cancelled.state==TaskState::cancelled&&fixture.requests==before,"cancel without network");
 check(fixture.seo_forbidden==0,"never requested excluded paths");
 std::cout<<"PASS verified native SEO crawl and robots enforcement\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
