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
auto archive=parse_m3u("#EXTM3U\n#EXTINF:-1 catchup=\"append\" catchup-source=\"?utc={utc}&duration=${duration}&end={utcend}&offset={offset}\" catchup-days=\"7\",Архив\nhttps://example.test/live.ts?token=owned\n").channels.front();
check(archive.catchup=="append"&&archive.catchup_days==7&&supports_archive(archive),"Archive metadata parsed");
auto ar=archive_url(archive,1799996100,1799996400,1800000000);
check(ar&&*ar=="https://example.test/live.ts?token=owned&utc=1799996100&duration=300&end=1799996400&offset=3900","Archive append with existing query");
auto arround=channel_list_from_json(channel_list_json({archive}));check(arround[0].catchup_source==archive.catchup_source&&arround[0].catchup_days==7,"Archive metadata encrypted-list-compatible roundtrip");
check(!archive_url(archive,1790000000,1790000300,1800000000)&&!archive_url(archive,1800000000,1800000300,1800000000)&&!archive_url(archive,4,3,1800000000),"Archive retention and no future/reversed interval");
auto old=channel_list_from_json(Json::array({{{"name","old"},{"group","x"},{"id","id"},{"url","https://example.test/live"}}}));check(old.size()==1&&!supports_archive(old[0]),"Old protected store compatible");
archive.catchup="fs";archive.catchup_source.clear();archive.url="https://example.test/a/live.m3u8?auth=owned";ar=archive_url(archive,1799996100,1799996400,1800000000);
check(ar&&*ar=="https://example.test/a/timeshift_abs-1799996100.m3u8?auth=owned","Flussonic archive");
archive.catchup="default";archive.catchup_source="/archive/{Y}/{m}/{d}/{H}{M}{S}.ts?now={lutc}";auto when=xmltv_time("20261227090203 +0000");
ar=archive_url(archive,when,when+60,when+90);
check(ar&&*ar=="https://example.test/archive/2026/12/27/090203.ts?now="+std::to_string(when+90),"Archive UTC calendar fields");
archive.catchup_source="https://other.test/archive/{utc}";check(!supports_archive(archive),"External archive refused");
archive.catchup_source="http://example.test/archive/{utc}";check(!supports_archive(archive),"Downgrade refused");
archive.catchup_source="/archive/{unknown}";check(!supports_archive(archive),"Unknown template refused");
archive.catchup="none";archive.catchup_source="";check(!supports_archive(archive),"Explicit no archive");
check(last_past_program(guide,"test",251)==&guide[0]&&last_past_program(guide,"test",300)==&guide[1]&&!last_past_program(guide,"unknown",500),"Latest completed programme");
auto multi=parse_m3u("#EXTM3U\n#EXTINF:-1,LAN\nudp://@239.1.2.3:5000\n#EXTINF:-1,RTP\nrtp://239.1.2.4:5001\n");
check(multi.channels.size()==2&&multi.channels[1].url=="rtp://@239.1.2.4:5001","Local multicast M3U parse");
check(channel_list_from_json(channel_list_json(multi.channels))[0].url=="udp://@239.1.2.3:5000","Multicast protected store");
check(playback_url(multi.channels[0].url,"http://192.168.1.1:4022")=="http://192.168.1.1:4022/udp/239.1.2.3:5000","udpxy UDP target");
check(playback_url(multi.channels[1].url,"http://127.0.0.1:4022")=="http://127.0.0.1:4022/rtp/239.1.2.4:5001","udpxy RTP target");
reject([&]{playback_url(multi.channels[0].url,"");},"No fake multicast playback");
reject([]{validate_udpxy("http://example.test:4022");},"No public/host udpxy");reject([]{validate_udpxy("http://192.168.1.1:4022/?token=1");},"No credentials/path query on gateway");
for(const auto& url:{"udp://192.168.1.1:5000","udp://224.0.0.1:5000","rtp://232.1.2.3:5000","udp://239.1.2.3:80","udp://239.1.2.3:99999","udp://239.1.2.3:5000/x"})
reject([&]{parse_multicast_url(url);},"Invalid multicast endpoint");
check(multicast_range("239.10.0.5/29",5000,false).size()==8&&multicast_range("239.10.0.1/32",5000,true).front().rtp,"Bounded local multicast masks");
reject([]{multicast_range("239.0.0.0/24",5000,false);},"Range cap");reject([]{multicast_range("224.0.0.1/32",5000,false);},"Only administrative range");
std::vector<unsigned char> ts(188,0xff);ts[0]=0x47;ts[1]=0x1f;ts[2]=0xff;ts[3]=0x10;
check(multicast_ts_payload(ts,false).size()==188,"UDP MPEG-TS");
std::vector<unsigned char> rtp(12,0);rtp[0]=0x80;rtp[1]=33;rtp.insert(rtp.end(),ts.begin(),ts.end());
check(multicast_ts_payload(rtp,true).size()==188,"RTP MPEG-TS payload");rtp[0]=0x90;check(multicast_ts_payload(rtp,true).empty(),"Invalid RTP extension");
std::cout<<n<<" IPTV parser checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
