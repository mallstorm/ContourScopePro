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
 RouteRestoreCoordinator restore;const PhysicalRouteObservation a_network{true,false,"A"},b_network{true,false,"B"},other{true,true,"A"},offline{};auto generation=restore.begin(1000,10000);
 require(restore.observe(generation,1500,offline,true)==RouteRestoreDecision::waiting,"Restore must wait for physical network");
 require(restore.observe(generation,2000,a_network,true)==RouteRestoreDecision::stabilizing&&restore.observe(generation,2500,a_network,true)==RouteRestoreDecision::stabilizing,"Need two separated physical samples");
 require(restore.observe(generation,3000,other,true)==RouteRestoreDecision::waiting&&restore.observe(generation,3500,a_network,true)==RouteRestoreDecision::stabilizing,"Other route resets restoration stability");
 require(restore.observe(generation,4000,b_network,true)==RouteRestoreDecision::stabilizing&&restore.observe(generation,5000,b_network,true)==RouteRestoreDecision::start_once,"Only one start on stable actual network");
 require(restore.observe(generation,6000,b_network,true)==RouteRestoreDecision::idle,"No repeated UAC/start attempt");
 generation=restore.begin(10000,3000);require(restore.observe(generation,10500,a_network,true)==RouteRestoreDecision::stabilizing,"New request");restore.cancel();require(restore.observe(generation,11500,a_network,true)==RouteRestoreDecision::idle,"Manual off cancels stale generation");
 generation=restore.begin(12000,3000);require(restore.observe(generation,12500,a_network,false)==RouteRestoreDecision::waiting&&restore.observe(generation,15000,a_network,true)==RouteRestoreDecision::expired,"Bounded wait while task blocks start");
 require(route_resume_same_physical("A",a_network)&&!route_resume_same_physical("A",b_network)&&!route_resume_same_physical("",a_network)&&!route_resume_same_physical("A",other),"Existing route resume may only confirm exact earlier physical identity");
 PhysicalRouteDriftGuard drift;drift.start(a_network);require(drift.observe(a_network,1000)==PhysicalDriftState::stable,"Exact physical baseline");
 require(drift.observe(b_network,2000)==PhysicalDriftState::suspect&&drift.observe(a_network,2500)==PhysicalDriftState::stable,"Transient observation never declares drift");
 require(drift.observe(b_network,3000)==PhysicalDriftState::suspect&&drift.observe(offline,4000)==PhysicalDriftState::changed,"Sustained physical change/loss stops");
 drift.start(offline);require(!drift.available()&&drift.observe(a_network,5000)==PhysicalDriftState::unavailable,"Unknown baseline is not verified");
 std::cout<<"PASS route monitor, cancellable bounded restore generation and sustained physical drift checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
