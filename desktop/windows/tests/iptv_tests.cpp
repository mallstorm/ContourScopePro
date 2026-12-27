#include "contour/iptv.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
auto p=parse_m3u("\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:-1 tvg-id=\"first\" group-title=\"News, Local\",Тест\r\n#EXTVLCOPT:http-user-agent=ignored\r\nhttps://example.test/live.m3u8?token=secret\r\n#EXTINF:-1,Duplicate\nhttps://example.test/live.m3u8?token=secret\n#EXTINF:-1,Invalid\nfile:///C:/secret\n#EXTINF:-1,Another\nhttp://192.168.1.2:8080/stream\n");
check(p.channels.size()==2&&p.skipped==2,"real playlists, invalid and duplicates");
check(p.channels[0].name=="Тест"&&p.channels[0].id=="first"&&p.channels[0].group=="News, Local","quoted metadata and UTF-8");
check(p.channels[0].url=="https://example.test/live.m3u8?token=secret","URL retained for selected playback");
check(p.channels[1].group=="Без группы","default group");
auto round=channel_list_from_json(channel_list_json(p.channels));check(round.size()==2&&round[1].url==p.channels[1].url,"protected data model roundtrip");
reject([]{parse_m3u("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nhttps://x.test/segment.ts");},"HLS segments not channels");
reject([]{parse_m3u("#EXTM3U\n#EXTINF:-1,No\nrtsp://x.test/stream");},"unsupported protocol");
reject([]{parse_m3u("#EXTM3U\n#EXTINF:-1,No\nhttps://user:password@x.test/stream");},"userinfo refused");
reject([]{validate_stream_url("https://x.test/live|User-Agent=bad");},"no special header syntax");
reject([]{validate_stream_url("https://x.test/live#fragment");},"no fragments");
reject([]{parse_m3u(std::string(1024*1024+1,'a'));},"max size");
reject([]{channel_list_from_json(Json::object());},"invalid storage");
reject([]{parse_m3u("#EXTM3U\n#EXTINF:-1,\xff\nhttps://x.test/a");},"invalid UTF-8 metadata");
check(xmltv_time("20261227120000 +0300")==xmltv_time("20261227090000 +0000"),"UTC schedule normalization");
reject([]{xmltv_time("20261227120000");},"ambiguous timezone");
reject([]{xmltv_time("20260230010000 +0000");},"calendar validation");
std::vector<TvProgram> guide{{"test","Program",100,200},{"test","Next",200,300}};
check(current_program(guide,"test",200)==&guide[1]&&!current_program(guide,"unknown",200),"schedule boundary and channel binding");
auto program=tv_program_from_json(tv_program_json(guide[0]));check(program.title=="Program"&&program.start==100&&program.end==200,"EPG serialization");
reject([]{tv_program_json({"x","bad",100,99});},"EPG reversed range");reject([]{tv_program_json({"x","bad",0,8*86400});},"EPG duration bound");
std::cout<<n<<" IPTV parser checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
