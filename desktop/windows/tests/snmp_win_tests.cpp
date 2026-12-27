#include "contour/snmp.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{if(argc!=2)return 1;auto port=static_cast<unsigned short>(std::stoi(argv[1]));
 auto get=snmp_read("127.0.0.1",port,"owned-read",snmp_oid("1.3.6.1.2.1.1.1.0"),false,{});
 if(!get.complete||get.rows.size()!=1||get.rows[0].value!="owned")throw std::runtime_error(get.note);
 auto walk=snmp_read("127.0.0.1",port,"owned-read",snmp_oid("1.3.6.1.2.1.1"),true,{});
 if(!walk.complete||walk.rows.size()!=2||walk.rows[1].value!="42")throw std::runtime_error(walk.note);
 std::stop_source stop;stop.request_stop();auto cancel=snmp_read("127.0.0.1",port,"owned-read",snmp_oid("1.3.6.1.2.1.1"),true,stop.get_token());if(!cancel.cancelled)throw std::runtime_error("cancel");
 std::cout<<"PASS actual loopback SNMP GET, GETNEXT, branch and cancel\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
