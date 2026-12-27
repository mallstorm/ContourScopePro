#include "contour/dish_catalog.hpp"
#include <iostream>
#include <stdexcept>
#include <random>
#include <algorithm>
using namespace contour;
unsigned n=0;void check(bool b,const char* why){if(!b)throw std::runtime_error(why);++n;}template<class F>void reject(F f,const char* why){try{f();}catch(const std::invalid_argument&){++n;return;}throw std::runtime_error(why);}
int main(){try{
 auto slots=dish_slots();check(slots.size()==36&&slots[0].orbital==-30&&slots.back().orbital==140,"Android orbital slots");
 auto named=bundled_dish_slots();check(named.rows.size()==209&&named.skipped==1,"Exact Android asset with invalid 180.1 excluded");
 check(std::any_of(named.rows.begin(),named.rows.end(),[](const auto& r){return r.orbital==13&&r.name.find("Hotbird 13F/13G")!=std::string::npos;}),"named satellite Hotbird");
 auto csv=parse_dish_text("# source\nTest;36,0;Channel;Provider;12345 H 27500;FTA;ТВ\nInvalid;181\nTest;36,0;Channel;Provider;12345 H 27500;FTA;ТВ\n");
 check(csv.rows.size()==1&&csv.skipped==2&&csv.rows[0].channel=="Channel"&&csv.rows[0].orbital==36,"Android CSV catalogue");
 auto f=parse_dish_text("eDVB services /4/\ntransponders\n00c00000:0001:0002\n s 12345000:27500000:0:3:3592:0:0\n/\nend\nservices\n0001:00c00000:0001:0002:1:0\nDemo TV\np:Owned,C:0100\n0002:00c00000:0001:0002:2:0\nDemo Radio\np:Owned\nend\n");
 check(f.rows.size()==2&&f.rows[0].orbital==-0.8&&f.rows[0].access=="CA","lamedb west position and CA tag");
 check(f.rows[1].kind=="Радио"&&f.rows[1].access=="FTA"&&f.rows[1].tuning.find("12345.000")!=std::string::npos,"lamedb transponder data and radio");
 check(orbital_label(-0.8).find("W")!=std::string::npos,"west slot label");
 reject([]{parse_dish_text("bad;nan\n");},"nonfinite position");
 reject([]{dish_tuning(100,27500000,0);},"invalid frequency");
 reject([]{dish_tuning(12345000,27500000,4);},"invalid polarization");
 reject([]{parse_dish_text(std::string("X\0;36",5));},"NUL");
 std::mt19937 rng(19);for(int i=0;i<4096;i++){std::string x(rng()%256,' ');for(auto& c:x)c=static_cast<char>(rng());try{parse_dish_text(x);}catch(const std::invalid_argument&){}}
 std::cout<<n<<" DVB catalog tests and 4096 malformed inputs passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
