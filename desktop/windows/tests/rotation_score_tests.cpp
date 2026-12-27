#include "contour/rotation_score.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
using namespace contour;
static unsigned tests=0;void need(bool ok){++tests;if(!ok)throw std::runtime_error("score check "+std::to_string(tests));}
int main(){try{
    ServerRating a,b;need(a.score(0)==0&&!a.eligible(0,180000));
    a.record({RatingOutcome::success,0,200,true});need(a.median()==200&&a.score(0)==52&&a.eligible(0,180000));
    for(std::uint64_t i=1;i<5;++i)a.record({RatingOutcome::success,i*60000,200,true});
    need(a.score(240000)>=90&&a.score(240000)<=100);need(a.median()==200);
    a.record({RatingOutcome::inconclusive,250000,-1,false});need(a.checks==5&&a.last_success);
    for(std::uint64_t i=0;i<5;++i)b.record({RatingOutcome::success,i*60000,5000,true});
    need(b.score(240000)<a.score(240000));ScoreSelection selection;std::vector<ServerRating> pool{a,b};need(selection.choose(pool,240000)==0);
    pool[0].record({RatingOutcome::failure,300000,-1,false});need(!pool[0].eligible(300000,180000)&&pool[0].failure_streak==1&&pool[0].score(300000)<a.score(300000));
    need(selection.choose(pool,300000)==1);
    pool[0].record({RatingOutcome::success,360000,100,true});pool[1].record({RatingOutcome::success,360000,5000,true});need(selection.choose(pool,360000)==1);
    for(std::uint64_t at=420000;at<=1200000;at+=60000){pool[0].record({RatingOutcome::success,at,100,true});pool[1].record({RatingOutcome::success,at,5000,true});}
    need(pool[0].score(1200000)-pool[1].score(1200000)<15&&selection.choose(pool,1200000)==1);
    for(std::uint64_t at=1260000;at<=2100000;at+=60000){pool[0].record({RatingOutcome::success,at,100,true});pool[1].record({RatingOutcome::success,at,5000,true});}
    need(pool[0].score(2100000)-pool[1].score(2100000)>=15&&selection.choose(pool,2100000)==0);need(!selection.choose(pool,2400000));
    ServerRating med;for(int i=1;i<=25;++i)med.record({RatingOutcome::success,static_cast<std::uint64_t>(i*1000),i*100,true});need(med.recent.size()==20&&med.median()==1550);
    bool denied=false;try{med.record({RatingOutcome::success,10,100,true});}catch(const std::invalid_argument&){denied=true;}need(denied);
    std::cout<<"PASS "<<tests<<" rating and transition checks\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

