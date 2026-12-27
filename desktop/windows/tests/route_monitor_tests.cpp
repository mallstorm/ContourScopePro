#include "contour/route_monitor.hpp"
#include <stdexcept>
#include <iostream>
#include <limits>
using namespace contour;
void require(bool result,const char* text){if(!result)throw std::runtime_error(text);}
int main(){try{
 RouteMonitorHistory h;h.observe(RouteCounterSample{1000,9,10},1000);require(!h.snapshot().available,"no inactive monitoring");
 h.start(1000);h.observe(RouteCounterSample{1000,100,200,0,0,0,0,true},1000);require(h.snapshot().available&&h.snapshot().total_rx==0&&!h.snapshot().rx_per_sec,"baseline is not measured transfer");
 h.observe(RouteCounterSample{2000,1100,2200,0,0,0,0,true},2000);auto a=h.snapshot();require(a.total_rx==1000&&a.total_tx==2000&&a.rx_per_sec==1000&&a.tx_per_sec==2000,"measured delta");
 h.observe({},3000);require(!h.snapshot().available&&!h.snapshot().rx_per_sec,"unavailable is not zero speed");
 h.observe(RouteCounterSample{4000,3100,4200,0,0,0,0,true},4000);require(!h.snapshot().rx_per_sec&&h.snapshot().total_rx==3000,"gap preserves observed total but not rate");
 h.observe(RouteCounterSample{5000,10,20,0,0,0,0,true},5000);require(h.snapshot().reset_count==1&&!h.snapshot().rx_per_sec&&h.snapshot().total_rx==3000,"counter reset does not wrap");
 h.observe(RouteCounterSample{6000,1010,2020,0,0,0,0,true},6000);require(h.snapshot().total_rx==4000&&h.snapshot().rx_per_sec==1000,"range after reset");
 for(int n=0;n<150;++n)h.observe({},7000+n*1000);require(h.snapshot().points.size()==120,"bounded graph");
 h.stop();require(!h.snapshot().active&&!h.snapshot().available&&h.snapshot().total_rx==4000,"stop preserves observed total");
 h.start(200000);require(h.snapshot().total_rx==0&&h.snapshot().points.empty(),"new session resets");
 std::cout<<"10 route monitor regression checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
