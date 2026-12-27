#include "contour/snmp.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
using B=std::vector<std::uint8_t>;void add(B& a,const B& b){a.insert(a.end(),b.begin(),b.end());}
B t(unsigned tag,B data){B b{static_cast<std::uint8_t>(tag),static_cast<std::uint8_t>(data.size())};add(b,data);return b;}
B sample(unsigned id,unsigned type,B value){B var=t(6,{43,6,1,2,1,1,1,0});add(var,t(type,value));B p=t(2,{static_cast<std::uint8_t>(id)});add(p,t(2,{0}));add(p,t(2,{0}));add(p,t(0x30,t(0x30,var)));B m=t(2,{1});add(m,t(4,{'r','o'}));add(m,t(0xa2,p));return t(0x30,m);}
int main(){unsigned n=0;try{auto need=[&](bool good,const char* why){++n;if(!good)throw std::runtime_error(why);};auto reject=[&](auto f,const char* why){bool bad=false;try{f();}catch(...){bad=true;}need(bad,why);};
 auto root=snmp_oid(".1.3.6.1.2.1.1");need(snmp_oid_text(root)=="1.3.6.1.2.1.1","OID parse");need(snmp_in_branch(root,snmp_oid("1.3.6.1.2.1.1.1.0"))&&!snmp_in_branch(root,snmp_oid("1.3.6.1.2.1.10")),"numeric branch");
 for(auto bad:{"3.1","1.40","1..2","1.2.","1","1.3.4294967296","1.-1"})reject([&]{snmp_oid(bad);},"invalid OID");
 auto q=snmp_query("ro",7,root,false),next=snmp_query("ro",7,root,true);need(q[9]==0xa0&&next[9]==0xa1,"GET/GETNEXT only");
 auto r=snmp_response(sample(7,4,{'o','w','n','e','d'}),"ro",7);need(r.value=="owned"&&r.oid==snmp_oid("1.3.6.1.2.1.1.1.0"),"text response");
 r=snmp_response(sample(7,2,{0xff}),"ro",7);need(r.value=="-1","signed integer");r=snmp_response(sample(7,0x46,{0,255,255,255,255,255,255,255,255}),"ro",7);need(r.value=="18446744073709551615","Counter64");r=snmp_response(sample(7,0x82,{}),"ro",7);need(r.end,"end of MIB");
 reject([]{snmp_response(sample(7,4,{65}),"other",7);},"community mismatch");reject([]{snmp_response(sample(7,4,{65}),"ro",8);},"request id mismatch");
 auto bad=sample(7,4,{65});bad.pop_back();reject([&]{snmp_response(bad,"ro",7);},"truncated");bad=sample(7,4,{65});bad.push_back(0);reject([&]{snmp_response(bad,"ro",7);},"trailing");
 for(unsigned seed=0;seed<4096;++seed){B bytes;unsigned z=seed+1;for(unsigned i=0;i<seed%80;++i){z=z*1664525+1013904223;bytes.push_back(static_cast<uint8_t>(z>>23));}try{snmp_response(bytes,"ro",7);}catch(const std::exception&){} }
 std::cout<<n<<" SNMP BER checks +4096 malformed datagrams passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
