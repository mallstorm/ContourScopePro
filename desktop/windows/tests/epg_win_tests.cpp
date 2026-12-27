#include "contour/epg_win.hpp"
#include "contour/subscription_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
if(argc==4&&std::string(argv[1])=="--https"){auto run=[&]{return parse_xmltv(download_xmltv_body(argv[2]));};if(std::string(argv[3])=="success"){auto guide=run();check(guide.programs.size()==1&&guide.programs[0].title=="Owned EPG","Downloaded EPG");}else reject([&]{(void)run();},"Unsafe EPG response accepted");std::cout<<"PASS native HTTPS XMLTV\n";return 0;}
auto g=parse_xmltv(R"xml(<?xml version="1.0" encoding="utf-8"?><tv><channel id="first"><display-name>Тест</display-name></channel><programme start="20261227120000 +0300" stop="20261227123000 +0300" channel="first"><title>Новости &amp; погода</title><desc>ignored</desc></programme><programme start="20261227093000 +0000" stop="20261227100000 +0000" channel="first"><title>Далее</title></programme><programme start="20261227100000" stop="20261227110000" channel="first"><title>unknown offset</title></programme></tv>)xml");
check(g.programs.size()==2&&g.skipped==1,"XMLTV programme parsing");
check(g.programs[0].title=="Новости & погода","XML entities and UTF8");
auto now=xmltv_time("20261227091500 +0000");auto p=current_program(g.programs,"first",now);
check(p&&p->title=="Новости & погода","offset converted to UTC");
p=current_program(g.programs,"first",xmltv_time("20261227093000 +0000"));check(p&&p->title=="Далее","adjacent boundary");
check(!current_program(g.programs,"unknown",now),"no invented guide");
reject([]{parse_xmltv("<!DOCTYPE tv [<!ENTITY x SYSTEM 'file:///C:/Windows/win.ini'>]><tv>&x;</tv>");},"DTD prohibited");
reject([]{parse_xmltv("<tv><programme></tv>");},"malformed document");
reject([]{parse_xmltv("<root/>");},"wrong root");
reject([]{xmltv_time("20260230010000 +0300");},"invalid calendar");
std::cout<<n<<" XMLTV/native checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
