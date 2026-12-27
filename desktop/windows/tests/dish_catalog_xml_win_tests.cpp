#include "contour/dish_catalog.hpp"
#include <iostream>
#include <stdexcept>
int main(){try{
auto x=contour::parse_dish_xml(R"(<satellites><sat name="Test slot" position="360"><transponder frequency="12345000" symbol_rate="27500000" polarization="0"/><transponder frequency="12346000" symbol_rate="27500000" polarization="9"/></sat><sat name="Invalid" position="2000"/></satellites>)");
if(x.rows.size()!=2||x.skipped!=2||x.rows[1].orbital!=36||x.rows[1].tuning.find("12345.000")==std::string::npos)throw std::runtime_error("DVB XML catalog mismatch");
bool refused=false;try{contour::parse_dish_xml("<!DOCTYPE satellites [<!ENTITY x SYSTEM 'file:///never'>]><satellites>&x;</satellites>");}catch(...){refused=true;}if(!refused)throw std::runtime_error("DVB XML DTD not refused");
std::cout<<"PASS satellites.xml positions, transponders, invalid polarization and DTD refusal\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
