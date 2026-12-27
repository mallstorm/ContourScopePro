#include "contour/speed.hpp"
#include <cmath>
#include <iostream>
#include <thread>
using namespace contour;
int main(){int n=0;auto check=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}check(bad,why);};try{
 auto& servers=speed_servers();check(servers.size()==16,"Android list parity");
 check(speed_download_url(servers[0],123456)=="https://speed.cloudflare.com/__down?bytes=123456","byte size");
 check(speed_download_url(servers[1],1048577).ends_with("ckSize=2"),"LibreSpeed MiB rounding");
 check(servers.back().up.empty()&&speed_download_url(servers.back(),32)==servers.back().down,"download-only no invented upload");
 check(custom_speed_server("https://example.com/test","").format==SpeedFormat::custom,"custom HTTPS");
 reject([]{custom_speed_server("http://example.com/file","");},"no plain public HTTP");
 reject([]{custom_speed_server("https://example.com/file?token=secret","");},"no secret query");
 SpeedSettings s;validate_speed_settings(s);s.cap_mib=0;reject([&]{validate_speed_settings(s);},"bounded payload mandatory");
 s.cap_mib=32;s.threads=9;reject([&]{validate_speed_settings(s);},"bounded worker count");
 auto stat=latency_stats({10.,20.,std::nullopt,30.,40.});check(stat.median_ms==25.&&stat.jitter_ms==10.&&std::abs(stat.missing_percent-20.)<0.001,"median jitter HTTP misses");
 check(!latency_stats({std::nullopt,std::nullopt}).median_ms,"no invented ping");
 check(speed_mbps(125000,1)==1.&&speed_value(8.,"mbs").find("1.00")!=std::string::npos,"bits and bytes");
 std::atomic<std::uint64_t> budget{1234567},allocated{0};
 std::vector<std::jthread> workers;for(unsigned i=0;i<8;++i)workers.emplace_back([&]{while(auto n=reserve_speed_bytes(budget,65536))allocated+=n;});for(auto& t:workers)t.join();
 check(allocated==1234567&&budget==0,"atomic traffic cap under contention");
 std::cout<<n<<" speed settings, server and payload budget checks passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
