#include "contour/radio_survey.hpp"
#include <iostream>
#include <stdexcept>
#include <random>
#include <cmath>
using namespace contour;
unsigned n=0;void check(bool b,const char* why){if(!b)throw std::runtime_error(why);++n;}template<class F> void reject(F f,const char* why){try{f();}catch(const std::invalid_argument&){++n;return;}throw std::runtime_error(why);}
const std::string H="time,sim,rat,serving,mcc,mnc,area,cid,pci,channel,dbm,detail,measured,latitude,longitude,accuracy\n";
int main(){try{
    auto csv=H+"\"1700000000000\",\"SIM 1\",\"LTE\",\"1\",\"250\",\"02\",\"10\",\"12345\",\"77\",\"1800\",\"-95\",\"text, quote \"\" and\nmore\",\"1700000000000\",\"47.25\",\"39.72\",\"8\"\n"
    +"1700000000100,Wi-Fi,Wi-Fi,,,,,,,,-65,,,47.2501,39.7201,10\n"
    +"1700000000200,SIM 1,LTE,0,250,02,10,999,1,1,-105,,,47.25,39.72,8\n"
    +"1700000000300,SIM 1,LTE,1,250,02,10,12345,77,1800,-95,,,NAN,39.72,8\n";
    auto samples=parse_android_survey_csv(csv);check(samples.rows.size()==3&&samples.skipped==1,"actual Android CSV schema and invalid coordinate");
    auto& a=samples.rows[0];check(a.mnc=="02"&&a.serving==true&&a.cid==12345&&a.dbm==-95&&a.point&&a.point->lat==47.25,"preserve MNC and actual values");
    check(!samples.rows[1].serving&&samples.rows[1].rat=="Wi-Fi"&&samples.rows[1].dbm==-65,"Wi-Fi without cellular identifiers");
    check(samples.rows[2].serving==false,"neighbor status");
    auto towers=parse_android_clf("# Contour\nL;250;02;10;0x3039;77;1800;47.251;39.721;20;Станция;90\nL;250;02;10;12345;77;1800;47.251;39.721;20;Duplicate;90\nN;250;02;20;68719476735;;123;;;;;\nL;250;02;10;2;;;91;50;;bad;\n");
    check(towers.rows.size()==2&&towers.skipped==2,"Android CLF import, hex, duplicate, coordinate bounds");
    check(towers.rows[0].name=="Станция"&&towers.rows[0].cid==12345&&towers.rows[0].bearing==90,"real cell catalog");
    check(survey_matches(a,towers.rows[0])&&!survey_matches(samples.rows[1],towers.rows[0]),"strict station identity");
    auto p=project_radio_map(samples.rows,towers.rows);check(p.points.size()==3&&p.width_km>0&&p.height_km>0,"serving route and explicit catalog coordinate");
    auto all=project_radio_map(samples.rows,towers.rows,true);check(all.points.size()==4,"neighbor mode");
    auto far_towers=towers.rows;auto far=far_towers[0];far.point=RadioPoint{-45,150};far_towers.push_back(far);check(project_radio_map(samples.rows,far_towers).points.size()==3,"exclude far catalog stations from route area");
    std::vector<SurveySample> cross(2);cross[0].point=RadioPoint{10,179.9};cross[1].point=RadioPoint{10,-179.9};auto map=project_radio_map(cross,{});check(map.width_km<30,"antimeridian wraps");
    check(project_radio_map({},{}).points.empty(),"no synthetic coverage");
    check(radio_signal_bars(0)==0&&radio_signal_bars(5)==5&&!radio_signal_bars(6)&&!radio_signal_bars(255),"actual Windows range zero is not missing");
    check(radio_data_class(32|64)=="LTE Advanced / 5G NR NSA"&&radio_data_class(128)=="5G NR SA"&&radio_data_class(0)=="Нет класса данных","WWAN bitmask");
    check(radio_data_class(256).find("0x00000100")!=std::string::npos,"unknown flags not relabeled");
    check(radio_registration(3)=="Домашняя сеть"&&radio_registration(6)=="Регистрация отклонена"&&radio_registration(17)=="Неизвестно","registration");
    check(radio_connectivity(3).find("Windows")!=std::string::npos&&radio_connectivity(-5)=="Неизвестно","OS internet hint");
    reject([&]{parse_android_survey_csv("time,lat,lon\n1,0,0\n");},"wrong header");
    reject([&]{parse_android_survey_csv(H+"\"unfinished");},"unterminated quote");
    reject([&]{parse_android_survey_csv(H+"1,2,3\n");},"wrong field count");
    reject([&]{parse_android_clf("L;250;02;10;2;;;47;;1;bad;\n");},"incomplete coordinates");
    reject([&]{parse_android_clf("L;250;02;10;68719476736;;;47;39;1;bad;\n");},"CID above range");
    reject([&]{parse_android_clf("L;250;02;10;2;;;47;39;1;bad;360\n");},"bearing bounds");
    reject([&]{parse_android_clf(std::string("abc\0xyz",7));},"NUL");
    check(android_survey_timestamp("1970-01-01T00:00:00Z")==0&&android_survey_timestamp("1970-01-01T00:00:01.123Z")==1123,"Android Instant timestamp");
    check(android_survey_timestamp("1970-01-01T00:00:01.1Z")==1100,"fraction normalization");
    reject([]{android_survey_timestamp("2026-02-30T00:00:00Z");},"invalid date");reject([]{android_survey_timestamp("2026-12-01T00:00:00+03:00");},"non-export timestamp");
    std::mt19937 rng(73);for(int i=0;i<4096;i++){std::string x(rng()%256,' ');for(auto& b:x)b=static_cast<char>(rng());try{parse_android_survey_csv(x);}catch(const std::invalid_argument&){}try{parse_android_clf(x);}catch(const std::invalid_argument&){}}
    std::cout<<n<<" radio/coverage checks and 4096 malformed inputs passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
