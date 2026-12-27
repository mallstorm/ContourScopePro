#include "contour/dav_path.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){unsigned n=0;try{
    auto require=[&](bool x,const char* why){++n;if(!x)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool failed=false;try{fn();}catch(...){failed=true;}require(failed,why);};
    require(dav_path("/dav/a%20b/",true)=="/dav/a%20b/","directory");
    require(dav_path("/dav/a%62",false)=="/dav/ab","canonical encoding");
    require(dav_child("/dav/","100% plan.txt",false)=="/dav/100%25%20plan.txt","name encoded");
    require(dav_child("/dav/","Ева",true)=="/dav/%D0%95%D0%B2%D0%B0/","Unicode path");
    require(dav_display_name("/dav/%D0%95%D0%B2%D0%B0/")=="Ева","Unicode display");
    require(dav_display_name("/dav/%FF")=="%FF","non-UTF8 displayed safely");
    require(dav_parent("/dav/","/dav/inner/")=="/dav/"&&dav_parent("/dav/","/dav/")=="/dav/","bounded parent");
    reject([]{dav_parent("/dav/","/other/");},"parent cannot escape");
    for(auto path:{"/dav/../x","/dav/%2e%2e/x","/dav/a%2Fb","/dav/a%5Cb","/dav/%00","/dav//x","/dav/x?foo","/dav/x#frag","/dav/%XZ","relative"})reject([=]{dav_path(path,false);},"unsafe path");
    require(dav_under_root("/dav/","/dav/file")&&!dav_under_root("/dav/","/davish/file"),"root segment");
    require(dav_immediate_child("/dav/","/dav/file",false)=="/dav/file"&&!dav_immediate_child("/dav/","/dav/a/b",false)&&!dav_immediate_child("/dav/","/dav/",true),"direct child only");
    require(dav_basic_token("user","pass")=="dXNlcjpwYXNz"&&dav_basic_token("","")=="Og==","Basic encoding");
    reject([]{dav_basic_token("x:y","p");},"colon in user");reject([]{dav_basic_token("x","p\r\n");},"header injection");
    std::cout<<n<<" WebDAV path checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
