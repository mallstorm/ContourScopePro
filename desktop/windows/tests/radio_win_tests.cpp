#include "contour/radio_win.hpp"
#include <iostream>
#include <stdexcept>
int main(){try{auto snapshot=contour::read_mobile_radio();if(snapshot.mobile.size()+snapshot.unclassified>snapshot.profiles_examined)throw std::runtime_error("impossible profile counts");
    for(const auto& item:snapshot.mobile)if(item.bars&&*item.bars>5)throw std::runtime_error("invalid OS signal bars");
    std::cout<<"PASS actual Windows NetworkInformation enumerated "<<snapshot.profiles_examined<<" profiles; WWAN="<<snapshot.mobile.size()<<"; unclassified="<<snapshot.unclassified<<". No hardware invented.\n";return 0;
}catch(const contour::RadioUnavailable& e){std::cout<<"SKIP OS WinRT NetworkInformation unavailable: "<<e.what()<<"\n";return 77;}
catch(const std::exception& e){std::cerr<<"Native radio failure: "<<e.what()<<"\n";return 1;}}
