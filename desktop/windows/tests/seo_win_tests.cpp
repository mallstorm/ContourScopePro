#include "loopback.hpp"
#include "contour/seo_win.hpp"
#include "contour/sitemap_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){try{
 LoopbackFixture fixture;SeoCrawlOptions opts;opts.root=Url::parse(fixture.url("/seo"));opts.max_pages=10;opts.max_depth=2;
 auto r=crawl_site(opts);auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
 for(const auto& f:r.facts)std::cout<<f.stage<<" "<<f.state<<" "<<f.detail<<"\n";
 check(r.state==TaskState::completed&&r.units_done==5&&fixture.seo_forbidden==0&&fixture.requests==8,"owned real crawl, no denied or query request");
 bool broken=false,dups=false,blocked=false;for(const auto& f:r.facts){if(f.stage=="Итог · ссылки"&&f.detail.find("404/410: 1")!=std::string::npos)broken=true;if(f.stage=="Итог · SEO"&&f.detail.find("дубли Title: 2")!=std::string::npos)dups=true;if(f.stage=="robots.txt"&&f.state=="blocked")blocked=true;}
 check(broken&&dups&&blocked,"real broken links, duplicate titles and disallow");
 bool from_map=false;for(const auto& f:r.facts)if(f.stage.starts_with("Страница")&&f.detail.find("/seo-sitemap-only")!=std::string::npos)from_map=true;check(from_map,"real sitemap-only URL crawled");
 auto sitemap=parse_sitemap_xml("<urlset><url><loc>https://example.com/a</loc></url></urlset>");check(!sitemap.index&&sitemap.locations.size()==1,"native XML Sitemap parsed");
 bool rejected=false;try{parse_sitemap_xml("<!DOCTYPE urlset [<!ENTITY e SYSTEM \"file:///C:/secret\">]><urlset><url><loc>&e;</loc></url></urlset>");}catch(...){rejected=true;}check(rejected,"Sitemap DTD forbidden");
 opts.max_pages=1;auto limited=crawl_site(opts);check(limited.state==TaskState::completed&&limited.result=="seo_crawl_limited"&&limited.units_done==1,"bounded page count");
 auto before=fixture.requests.load();std::stop_source stop;stop.request_stop();auto cancelled=crawl_site(opts,stop.get_token());check(cancelled.state==TaskState::cancelled&&fixture.requests==before,"cancel without network");
 check(fixture.seo_forbidden==0,"never requested excluded paths");
 std::cout<<"PASS verified native SEO crawl and robots enforcement\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
