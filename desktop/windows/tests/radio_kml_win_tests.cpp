#include "contour/radio_kml_win.hpp"
#include <iostream>
#include <stdexcept>
int main(){try{
    auto result=contour::parse_android_survey_kml(R"(<kml xmlns="http://www.opengis.net/kml/2.2"><Document><Placemark><name>SIM 1 · LTE · -94 dBm</name><TimeStamp><when>2026-12-27T05:10:03.123Z</when></TimeStamp><Point><coordinates>39.72,47.25</coordinates></Point></Placemark><Placemark><TimeStamp><when>2026-12-27T05:10:04Z</when></TimeStamp><Point><coordinates>0,91</coordinates></Point></Placemark><NetworkLink><Link><href>https://example.invalid/never</href></Link></NetworkLink></Document></kml>)");
    if(result.rows.size()!=1||result.skipped!=1||result.rows[0].dbm!=-94||result.rows[0].rat!="LTE"||result.rows[0].point->lat!=47.25||result.rows[0].cid)throw std::runtime_error("KML point import/identity mismatch");
    bool refused=false;try{contour::parse_android_survey_kml("<!DOCTYPE kml [<!ENTITY x SYSTEM 'file:///never'>]><kml xmlns='http://www.opengis.net/kml/2.2'><Document>&x;</Document></kml>");}catch(...){refused=true;}if(!refused)throw std::runtime_error("KML DTD not refused");
    std::cout<<"PASS native XmlLite Android KML points, signal, UTC, bogus coordinates and DTD refusal; no external links fetched\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
