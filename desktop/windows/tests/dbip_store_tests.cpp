#include "contour/dbip_store.hpp"
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace contour;
int main(){auto root=std::filesystem::temp_directory_path()/("contour-dbip-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));try{
    std::filesystem::create_directory(root);unsigned checks=0;auto need=[&](bool ok){if(!ok)throw std::runtime_error("DB-IP storage check "+std::to_string(checks+1));++checks;};
    auto city=root/"city.sqlite",asn=root/"asn.sqlite",bad=root/"bad.sqlite";
    std::istringstream source("192.0.2.128,192.0.2.255,EU,RU,Rostov,CityB,47,39\n2001:db8::,2001:db8::ffff,AS,JP,Tokyo,CityV6,35,139\n192.0.2.0,192.0.2.63,EU,RU,Rostov,CityA,46,38\n");
    auto result=build_dbip_staging(city,DbIpKind::city,source,"owned fixture");need(result.rows==3&&result.kind==DbIpKind::city);
    need(dbip_status(city,DbIpKind::city,true).rows==3);
    auto a=dbip_lookup(city,DbIpKind::city,dbip_key("192.0.2.63"));need(a&&a->city=="CityA"&&a->latitude==46);
    need(!dbip_lookup(city,DbIpKind::city,dbip_key("192.0.2.64")));
    auto six=dbip_lookup(city,DbIpKind::city,dbip_key("2001:db8::ffff"));need(six&&six->city=="CityV6");
    DbIpSearch q;q.country="ru";q.region="ros";q.city="city";auto cities=dbip_search(city,DbIpKind::city,q);need(cities.size()==2&&cities[0].city=="CityA"&&cities[1].city=="CityB");
    q.offset=1;q.limit=1;need(dbip_search(city,DbIpKind::city,q).front().city=="CityB");
    q.offset=0;q.city="%";need(dbip_search(city,DbIpKind::city,q).empty());
    std::istringstream asn_input("198.51.100.0,198.51.100.255,64496,Example Provider\n2001:db8::,2001:db8::ffff,64496,Example Provider\n203.0.113.0,203.0.113.255,0,Unknown\n");
    need(build_dbip_staging(asn,DbIpKind::asn,asn_input,"owned ASN fixture").rows==3);
    auto provider=dbip_lookup(asn,DbIpKind::asn,dbip_key("198.51.100.100"));need(provider&&provider->asn==64496&&provider->provider=="Example Provider");
    DbIpSearch p;p.asn=64496;need(dbip_search(asn,DbIpKind::asn,p).size()==2);p.asn.reset();p.provider="example";need(dbip_search(asn,DbIpKind::asn,p).size()==2);
    auto unknown=dbip_lookup(asn,DbIpKind::asn,dbip_key("203.0.113.1"));need(unknown&&!unknown->asn&&unknown->provider.empty());
    std::istringstream overlapping("192.0.2.0,192.0.2.100,1,one\n192.0.2.99,192.0.2.120,2,two\n");bool rejected=false;try{build_dbip_staging(bad,DbIpKind::asn,overlapping,"bad");}catch(...){rejected=true;}need(rejected&&!std::filesystem::exists(bad)&&dbip_status(asn,DbIpKind::asn).rows==3);
    std::stop_source stop;stop.request_stop();std::istringstream unused("192.0.2.0,192.0.2.1,1,one");rejected=false;try{build_dbip_staging(bad,DbIpKind::asn,unused,"cancelled",stop.get_token());}catch(...){rejected=true;}need(rejected&&!std::filesystem::exists(bad));
    rejected=false;try{build_dbip_staging(city,DbIpKind::city,unused,"no overwrite");}catch(...){rejected=true;}need(rejected&&dbip_status(city,DbIpKind::city).rows==3);
    std::filesystem::remove_all(root);std::cout<<"PASS "<<checks<<" real SQLite offline DB-IP checks\n";return 0;
}catch(const std::exception& e){std::filesystem::remove_all(root);std::cerr<<e.what()<<"\n";return 1;}}
