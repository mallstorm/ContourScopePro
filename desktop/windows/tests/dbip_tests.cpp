#include "contour/dbip.hpp"
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
using namespace contour;
int main(){try{
    unsigned checks=0;auto need=[&](bool ok){if(!ok)throw std::runtime_error("DB-IP check "+std::to_string(checks+1));++checks;};
    need(dbip_months(2026,1)==std::vector<std::string>{"2026-01","2025-12","2025-11","2025-10"});
    std::istringstream source("ip_start,ip_end,continent,country,stateprov,city,latitude,longitude\r\n192.0.2.0,192.0.2.127,EU,ZZ,\"quoted, province\",\"city \"\"name\"\"\",0,0\r\n192.0.2.128,192.0.2.255,EU,RU,Ростовская область,Ростов-на-Дону,47.22,39.72\r\n2001:db8::,2001:db8::ffff,AS,JP,Tokyo,\"multiline\ncity\",35,139");
    auto header=dbip_csv_record(source);need(header&&dbip_header(DbIpKind::city,*header));
    auto one=dbip_row(DbIpKind::city,*dbip_csv_record(source)),two=dbip_row(DbIpKind::city,*dbip_csv_record(source)),six=dbip_row(DbIpKind::city,*dbip_csv_record(source));
    need(one.first.family==4&&one.first.text()=="192.0.2.0"&&one.last.text()=="192.0.2.127");
    need(one.region=="quoted, province"&&one.city=="city \"name\""&&!one.latitude&&!one.longitude);
    need(two.city=="Ростов-на-Дону"&&two.latitude&&*two.latitude==47.22&&two.longitude&&*two.longitude==39.72);
    need(six.first.family==6&&six.first.text()=="2001:db8::"&&six.city=="multiline city");
    need(dbip_cidrs(one)==std::vector<std::string>{"192.0.2.0/25"});need(dbip_cidrs(six)==std::vector<std::string>{"2001:db8::/112"});
    auto edge=dbip_row(DbIpKind::asn,{"192.0.2.1","192.0.2.6","64496","Owned"});need(dbip_cidrs(edge)==std::vector<std::string>{"192.0.2.1/32","192.0.2.2/31","192.0.2.4/31","192.0.2.6/32"});
    need(dbip_ordered(one,two)&&dbip_ordered(two,six)&&!dbip_ordered(two,one)&&!dbip_ordered(one,one));
    need(!dbip_csv_record(source));
    std::istringstream asn("\xef\xbb\xbf\"198.51.100.0\",198.51.100.255,64496,\"Example, Provider\"\n203.0.113.0,203.0.113.255,0,Unknown\n");
    auto provider=dbip_row(DbIpKind::asn,*dbip_csv_record(asn));need(provider.asn==64496&&provider.provider=="Example, Provider");
    auto unknown=dbip_row(DbIpKind::asn,*dbip_csv_record(asn));need(!unknown.asn&&unknown.provider.empty());
    for(auto bad:{"192.0.2.1,192.0.2.0,10,reverse","192.0.2.0,2001:db8::,10,mixed","192.0.2.0/24,192.0.2.255,10,range","192.0.2.0,192.0.2.255,4294967296,big","192.0.2.0,192.0.2.255,-1,negative","192.0.2.0,192.0.2.255,10,\"open","192.0.2.0,192.0.2.255,10,\"closed\"junk","192.0.2.0,192.0.2.255,10,too,many"}){
        bool rejected=false;try{std::istringstream in(bad);(void)dbip_row(DbIpKind::asn,*dbip_csv_record(in));}catch(...){rejected=true;}need(rejected);
    }
    for(auto bad:{"192.0.2.0,192.0.2.1,EU,RU,Region,City,91,0","192.0.2.0,192.0.2.1,EU,RU,Region,City,nan,0","192.0.2.0,192.0.2.1,EU,USA,Region,City,1,0"}){
        bool rejected=false;try{std::istringstream in(bad);(void)dbip_row(DbIpKind::city,*dbip_csv_record(in));}catch(...){rejected=true;}need(rejected);
    }
    bool oversize=false;try{std::istringstream in(std::string(16385,'x'));(void)dbip_csv_record(in);}catch(...){oversize=true;}need(oversize);
    std::mt19937 rng(17);for(unsigned n=0;n<4096;++n){std::string random(rng()%256,' ');for(char& c:random)c=static_cast<char>(rng()%256);try{std::istringstream in(random);if(auto f=dbip_csv_record(in)){if(f->size()==4)(void)dbip_row(DbIpKind::asn,*f);else if(f->size()==8)(void)dbip_row(DbIpKind::city,*f);}}catch(const std::exception&){}}
    std::cout<<"PASS "<<checks<<" DB-IP CSV/range tests + 4096 malformed inputs\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
