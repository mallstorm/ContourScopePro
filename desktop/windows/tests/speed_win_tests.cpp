#include "contour/speed_win.hpp"
#include <iostream>
using namespace contour;
int main(int argc,char** argv){try{
 if(argc!=2)throw std::runtime_error("Owned loopback address required");auto origin=Url::parse(argv[1]);
 SpeedSettings settings;settings.automatic=false;settings.seconds=5;settings.threads=2;settings.pings=3;settings.cap_mib=2;settings.loaded_ping=true;
 auto report=run_speed_fixture(settings,origin);for(auto& f:report.facts)std::cout<<f.stage<<" "<<f.state<<" "<<f.detail<<"\n";
 if(report.state!=TaskState::completed||report.result!="speed_observed")throw std::runtime_error("Actual native transfer failed");
 bool down=false,up=false,ping=false;for(auto& f:report.facts){if(f.stage=="Скачивание"&&f.state=="observed"&&f.detail.find("2097152 Б")!=std::string::npos)down=true;if(f.stage=="Отдача"&&f.state=="observed"&&f.detail.find("2097152 Б")!=std::string::npos)up=true;if(f.stage=="Задержка"&&f.state=="observed")ping=true;}
 if(!down||!up||!ping)throw std::runtime_error("Missing real measured payload/latency");
 std::stop_source stop;stop.request_stop();if(run_speed_fixture(settings,origin,stop.get_token()).state!=TaskState::cancelled)throw std::runtime_error("Pre-cancel failed");
 std::cout<<"PASS actual WinHTTP multi-stream download/upload budget and latency\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
