#include "contour/route_monitor.hpp"
#include <limits>
#include <algorithm>
namespace contour {
namespace {
std::uint64_t add(std::uint64_t a,std::uint64_t b){return b>std::numeric_limits<std::uint64_t>::max()-a?std::numeric_limits<std::uint64_t>::max():a+b;}
void append(RouteMonitorSnapshot& s,RouteRatePoint p){s.points.push_back(p);if(s.points.size()>120)s.points.erase(s.points.begin());}
}
bool route_resume_same_physical(const std::string& active_identity,const PhysicalRouteObservation& observation)noexcept{return !active_identity.empty()&&observation.ready&&!observation.other_route&&observation.identity==active_identity;}
std::uint64_t RouteRestoreCoordinator::begin(std::uint64_t now,std::uint64_t wait_ms){
    ++generation_;deadline_=add(now,std::min<std::uint64_t>(wait_ms,120000));candidate_.clear();first_ms_=0;pending_=true;return generation_;
}
void RouteRestoreCoordinator::cancel()noexcept{++generation_;pending_=false;candidate_.clear();first_ms_=0;}
RouteRestoreDecision RouteRestoreCoordinator::observe(std::uint64_t generation,std::uint64_t now,const PhysicalRouteObservation& observation,bool eligible){
    if(!pending_||generation!=generation_)return RouteRestoreDecision::idle;
    if(now>=deadline_){pending_=false;candidate_.clear();return RouteRestoreDecision::expired;}
    if(!eligible||!observation.ready||observation.other_route||observation.identity.empty()){candidate_.clear();first_ms_=0;return RouteRestoreDecision::waiting;}
    if(candidate_!=observation.identity||now<first_ms_){candidate_=observation.identity;first_ms_=now;return RouteRestoreDecision::stabilizing;}
    if(now-first_ms_<1000)return RouteRestoreDecision::stabilizing;
    pending_=false;candidate_.clear();return RouteRestoreDecision::start_once;
}
void PhysicalRouteDriftGuard::start(const PhysicalRouteObservation& observation){baseline_=observation.ready&&!observation.other_route?observation.identity:std::string{};mismatch_since_.reset();}
PhysicalDriftState PhysicalRouteDriftGuard::observe(const PhysicalRouteObservation& observation,std::uint64_t now){
    if(baseline_.empty())return PhysicalDriftState::unavailable;
    if(route_resume_same_physical(baseline_,observation)){mismatch_since_.reset();return PhysicalDriftState::stable;}
    if(!mismatch_since_||now<*mismatch_since_){mismatch_since_=now;return PhysicalDriftState::suspect;}
    return now-*mismatch_since_>=1000?PhysicalDriftState::changed:PhysicalDriftState::suspect;
}
void RouteMonitorHistory::start(std::uint64_t now){state_={};state_.active=true;state_.start_ms=now;previous_.reset();gap_=false;}
void RouteMonitorHistory::stop(){state_.active=false;state_.available=false;state_.rx_per_sec.reset();state_.tx_per_sec.reset();previous_.reset();gap_=false;}
void RouteMonitorHistory::observe(std::optional<RouteCounterSample> sample,std::uint64_t now){
    if(!state_.active)return;
    state_.rx_per_sec.reset();state_.tx_per_sec.reset();
    if(!sample){state_.available=false;state_.link_up=false;gap_=true;append(state_,{now,{},{}});return;}
    auto v=*sample;state_.available=true;state_.link_up=v.link_up;state_.last_ms=v.time_ms;
    state_.errors_rx=v.rx_errors;state_.errors_tx=v.tx_errors;state_.discards_rx=v.rx_discards;state_.discards_tx=v.tx_discards;
    if(previous_){
        auto old=*previous_;
        if(v.time_ms<=old.time_ms||v.rx<old.rx||v.tx<old.tx||v.rx_errors<old.rx_errors||v.tx_errors<old.tx_errors||v.rx_discards<old.rx_discards||v.tx_discards<old.tx_discards){++state_.reset_count;}
        else{
            const auto dt=v.time_ms-old.time_ms;auto dr=v.rx-old.rx,dx=v.tx-old.tx;
            state_.total_rx=add(state_.total_rx,dr);state_.total_tx=add(state_.total_tx,dx);
            if(!gap_&&dt>=250&&dt<=5000&&v.link_up&&old.link_up){state_.rx_per_sec=static_cast<double>(dr)*1000.0/static_cast<double>(dt);state_.tx_per_sec=static_cast<double>(dx)*1000.0/static_cast<double>(dt);}
        }
    }
    append(state_,{v.time_ms,state_.rx_per_sec,state_.tx_per_sec});previous_=v;gap_=false;
}
}
