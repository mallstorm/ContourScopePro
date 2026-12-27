#include "contour/seo.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
auto p=inspect_html(R"html(<!doctype html><HTML LANG=ru><head><TITLE>Тест &amp; &#x41; | useful title</TITLE><meta content='Example description' NAME=description><meta name=robots content="noindex,follow"><link href="/page" rel="alternate canonical"><meta name=viewport content="width=device-width"><base href="/catalog/"></head><body><!-- <h1>fake</h1> --><script>"<h1>fake</h1><a href='/bad'>";</script><style>.x{content:'<h1>'}</style><h1>Real</h1><h2>Second</h2><img src=x><img alt="" src=y><a href='../foo#x'>one</a><a href='../foo#x'>duplicate</a><a href="https://external.test/a">foreign</a></body></html>)html");
check(p.parsed&&p.title=="Тест & A | useful title","real title, entity decode");
check(p.description=="Example description"&&p.canonical=="/page"&&p.language=="ru"&&p.viewport=="width=device-width"&&p.base_href=="/catalog/","quoted attributes case/order");
check(p.h1==1&&p.h2==1&&p.images==2&&p.missing_alt==1,"ignore script/comment and distinguish empty alt");
check(p.links_seen==3&&p.links.size()==2,"dedup links");
auto base=Url::parse("https://site.test/catalog/page");
check(same_origin_link(base,"../foo#x")->path=="/foo","relative path normalize");
check(same_origin_link(base,"child")->path=="/catalog/child","relative child");
check(!same_origin_link(base,"https://external.test/a")&&!same_origin_link(base,"//external.test/x")&&!same_origin_link(base,"http://site.test/a"),"same origin only");
check(!same_origin_link(base,"javascript:alert(1)")&&!same_origin_link(base,"/path?token=secret")&&!same_origin_link(base,"/%2e%2e/a"),"no scripted URLs, query secrets or encoded dot");
auto fs=seo_facts(p,base);bool nio=false;for(const auto& fact:fs)if(fact.stage=="SEO · robots meta"&&fact.state=="warning")nio=true;check(nio,"noindex not mistaken for successful indexing");
auto r=parse_robots("User-agent: *\nDisallow: /private\nAllow: /private/public\nDisallow: /*.zip$\nUser-agent: Other\nDisallow: /\n");
check(!r.allowed(Url::parse("https://site.test/private/a"))&&r.allowed(Url::parse("https://site.test/private/public/a")),"robots longest match");
check(!r.allowed(Url::parse("https://site.test/file.zip"))&&r.allowed(Url::parse("https://site.test/file.zip/a")),"robots wildcard end anchor");
check(r.allowed(Url::parse("https://site.test/")),"unrelated agent ignored");
auto specific=parse_robots("User-agent: *\nDisallow: /\nUser-agent: ContourScopePro\nDisallow: /private\n");
check(specific.allowed(Url::parse("https://site.test/"))&&!specific.allowed(Url::parse("https://site.test/private")),"specific user agent");
auto equal=parse_robots("User-agent: *\nDisallow: /same\nAllow: /same\n");check(equal.allowed(Url::parse("https://site.test/same")),"allow wins equal specificity");
reject([]{parse_robots("User-agent: *\nDisallow: /%2fprivate");},"encoded rules fail closed");
check(!r.allowed(Url::parse("https://site.test/%70rivate")),"encoded paths not crawled");
reject([]{inspect_html(std::string(2*1024*1024+1,'a'));},"HTML limit");
std::cout<<n<<" SEO parser/robots checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
