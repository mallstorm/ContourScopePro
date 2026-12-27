#include "contour/rotation_score.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace contour {
namespace {
double percent(double x){return std::clamp(x,0.0,100.0);}
double latency_score(long long ms){
    if(ms<0)return 0.;if(ms<=200)return 100.;if(ms>=5000)return 0.;return 100.0*(5000-ms)/4800.;
}
std::uint64_t elapsed(std::uint64_t now,std::uint64_t then){return now>=then?now-then:0;}
}
void ServerRating::record(RatingObservation o){
    if(checked_at&&o.at_ms<*checked_at)throw std::invalid_argument("Non-monotonic rating sample");
    if(o.outcome!=RatingOutcome::success&&o.outcome!=RatingOutcome::failure&&o.outcome!=RatingOutcome::inconclusive)throw std::invalid_argument("Invalid rating outcome");
    if(o.outcome==RatingOutcome::inconclusive)return;
    if(o.outcome==RatingOutcome::success&&(o.latency_ms<0||o.latency_ms>60000))throw std::invalid_argument("Invalid measured latency");
    // Bounded active-session counters; halve exact tallies only in a practically unreachable long session.
    if(checks==std::numeric_limits<std::uint64_t>::max()/100){checks/=2;successes/=2;}
    if(o.outcome==RatingOutcome::success){
        if(failure_streak||!alive_since)alive_since=o.at_ms;
        ++successes;failure_streak=0;success_at=o.at_ms;https=o.https;last_success=true;
        recent.push_back(o.latency_ms);if(recent.size()>20)recent.erase(recent.begin());
    }else{
        if(!failure_streak||!checked_at||elapsed(o.at_ms,*checked_at)>=60000)failure_streak=std::min<std::uint64_t>(failure_streak+1,1000);
        alive_since.reset();last_success=false;
    }
    checked_at=o.at_ms;++checks;
}
long long ServerRating::median()const{
    if(recent.empty())return -1;auto sorted=recent;std::sort(sorted.begin(),sorted.end());auto i=sorted.size()/2;
    return sorted.size()%2?sorted[i]:(sorted[i-1]+sorted[i])/2;
}
int ServerRating::score(std::uint64_t now)const{
    if(!checks)return 0;
    double stability=0.;
    if(successes&&success_at){
        double jitter=50.;
        if(recent.size()>=2){double mean=0.;for(auto n:recent)mean+=n;mean/=recent.size();double var=0.;for(auto n:recent)var+=(n-mean)*(n-mean);var/=recent.size();jitter=percent(100.-100.*std::sqrt(var)/(mean+1.));}
        const double freshness=percent(100.-100.*elapsed(now,*success_at)/21600000.);
        const double uptime=alive_since?percent(100.*elapsed(now,*alive_since)/3600000.):0.;
        stability=percent(jitter*.5+freshness*.3+uptime*.2-25.*failure_streak);
    }
    double success_rate=static_cast<double>((successes*100)/checks);
    double raw=success_rate*.4+latency_score(median())*.2+stability*.3+(https?10.:0.);
    double confidence=.5+.5*static_cast<double>(std::min<std::uint64_t>(checks,5))/5.;
    return static_cast<int>(std::lround(percent(raw*confidence)));
}
bool ServerRating::eligible(std::uint64_t now,std::uint64_t freshness)const{
    return last_success&&checked_at&&success_at&&now>=*success_at&&now-*success_at<=freshness;
}
std::optional<std::size_t> ScoreSelection::choose(const std::vector<ServerRating>& ratings,std::uint64_t now,std::uint64_t freshness){
    if(ratings.size()<2||ratings.size()>17||!freshness)throw std::invalid_argument("Invalid rating pool");
    if(last_evaluation_>now)throw std::invalid_argument("Non-monotonic selection clock");
    std::optional<std::size_t> best;
    auto better=[&](std::size_t a,std::size_t b){
        int x=ratings[a].score(now),y=ratings[b].score(now);if(x!=y)return x>y;
        auto m=ratings[a].median(),n=ratings[b].median();return m!=n?m<n:a<b;
    };
    for(std::size_t n=0;n<ratings.size();++n)if(ratings[n].eligible(now,freshness)&&(!best||better(n,*best)))best=n;
    if(!current_||*current_>=ratings.size()||!ratings[*current_].eligible(now,freshness)){
        current_=best;last_evaluation_=now;return current_;
    }
    if(elapsed(now,last_evaluation_)>=15*60000){
        last_evaluation_=now;
        if(best&&*best!=*current_&&ratings[*best].score(now)>=ratings[*current_].score(now)+15)current_=best;
    }
    return current_;
}
}

