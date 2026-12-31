#include "contour/snmp.hpp"
#include "contour/snmp_live_ticket.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
using B=std::vector<std::uint8_t>;void add(B& a,const B& b){a.insert(a.end(),b.begin(),b.end());}
B t(unsigned tag,B data){B b{static_cast<std::uint8_t>(tag)};auto n=data.size();if(n<128)b.push_back(static_cast<std::uint8_t>(n));else if(n<=255){b.push_back(0x81);b.push_back(static_cast<std::uint8_t>(n));}else{b.push_back(0x82);b.push_back(static_cast<std::uint8_t>(n>>8));b.push_back(static_cast<std::uint8_t>(n));}add(b,data);return b;}
B sample(unsigned id,unsigned type,B value){B var=t(6,{43,6,1,2,1,1,1,0});add(var,t(type,value));B p=t(2,{static_cast<std::uint8_t>(id)});add(p,t(2,{0}));add(p,t(2,{0}));add(p,t(0x30,t(0x30,var)));B m=t(2,{1});add(m,t(4,{'r','o'}));add(m,t(0xa2,p));return t(0x30,m);}
int main(){unsigned n=0;try{auto need=[&](bool good,const char* why){++n;if(!good)throw std::runtime_error(why);};auto reject=[&](auto f,const char* why){bool bad=false;try{f();}catch(...){bad=true;}need(bad,why);};
 auto root=snmp_oid(".1.3.6.1.2.1.1");need(snmp_oid_text(root)=="1.3.6.1.2.1.1","OID parse");need(snmp_in_branch(root,snmp_oid("1.3.6.1.2.1.1.1.0"))&&!snmp_in_branch(root,snmp_oid("1.3.6.1.2.1.10")),"numeric branch");
 for(auto bad:{"3.1","1.40","1..2","1.2.","1","1.3.4294967296","1.-1"})reject([&]{snmp_oid(bad);},"invalid OID");
 auto q=snmp_query("ro",7,root,false),next=snmp_query("ro",7,root,true);need(q[9]==0xa0&&next[9]==0xa1,"GET/GETNEXT only");
 auto r=snmp_response(sample(7,4,{'o','w','n','e','d'}),"ro",7);need(r.value=="owned"&&r.oid==snmp_oid("1.3.6.1.2.1.1.1.0"),"text response");
 r=snmp_response(sample(7,2,{0xff}),"ro",7);need(r.value=="-1","signed integer");r=snmp_response(sample(7,0x46,{0,255,255,255,255,255,255,255,255}),"ro",7);need(r.value=="18446744073709551615","Counter64");r=snmp_response(sample(7,0x82,{}),"ro",7);need(r.end,"end of MIB");
 reject([]{snmp_response(sample(7,4,{65}),"other",7);},"community mismatch");reject([]{snmp_response(sample(7,4,{65}),"ro",8);},"request id mismatch");
 auto bad=sample(7,4,{65});bad.pop_back();reject([&]{snmp_response(bad,"ro",7);},"truncated");bad=sample(7,4,{65});bad.push_back(0);reject([&]{snmp_response(bad,"ro",7);},"trailing");
 const auto exact=snmp_oid("1.3.6.1.2.1.1.1.0"),later=snmp_oid("1.3.6.1.2.1.1.2.0");
 need(snmp_scoped_response(sample(7,4,{'v'}),"ro",7,exact,false).value=="v","scoped GET exact");
 need(snmp_scoped_response(sample(7,4,{'v'}),"ro",7,root,true).oid==exact,"scoped GETNEXT monotone");
 for(auto tag:{0x80u,0x81u}) {
   need(snmp_scoped_response(sample(7,tag,{}),"ro",7,exact,false).end,"GET exact exception");
   reject([&]{snmp_scoped_response(sample(7,tag,{}),"ro",7,exact,true);},"GETNEXT rejects noSuch exception");
   reject([&]{snmp_scoped_response(sample(7,tag,{}),"ro",7,later,false);},"GET exception wrong OID");
 }
 need(snmp_scoped_response(sample(7,0x82,{}),"ro",7,exact,true).end,"GETNEXT exact endOfMibView");
 reject([&]{snmp_scoped_response(sample(7,0x82,{}),"ro",7,root,true);},"GETNEXT exception wrong OID");
 reject([&]{snmp_scoped_response(sample(7,0x82,{}),"ro",7,exact,false);},"GET refuses endOfMibView");
 reject([&]{snmp_scoped_response(sample(7,4,{'v'}),"ro",7,exact,true);},"GETNEXT duplicate OID");
 reject([&]{snmp_scoped_response(sample(7,4,{'v'}),"ro",7,later,true);},"GETNEXT decreasing OID");
 reject([&]{snmp_scoped_response(sample(7,4,{'v'}),"ro",7,root,false);},"GET mismatched OID");
 reject([&]{snmp_scoped_response(sample(7,0x47,{'v'}),"ro",7,exact,false);},"unknown type denied scoped");
 need(snmp_response(sample(7,0x47,{'v'}),"ro",7).type=="BER tag 71","legacy unknown preserved");
 reject([&]{snmp_scoped_response(sample(7,4,B(1025,'v')),"ro",7,exact,false);},"oversized OCTET not truncated");
 need(snmp_scoped_response(sample(7,4,B(1024,'v')),"ro",7,exact,false).value.size()==1024,"exact bounded OCTET");
 reject([&]{snmp_scoped_response(sample(0,4,{'v'}),"ro",0,exact,false);},"zero request id refused");
 need(snmp_response(sample(7,5,{}),"ro",7).type=="Null","legacy NULL display preserved");
 reject([&]{snmp_scoped_response(sample(7,5,{}),"ro",7,exact,false);},"scoped GET NULL is not a response value");
 reject([&]{snmp_scoped_response(sample(7,5,{}),"ro",7,root,true);},"scoped GETNEXT NULL monotone but not a response value");

 unsigned accepted_scoped=0;
 for(unsigned seed=0;seed<4096;++seed){B bytes;unsigned z=seed+1;for(unsigned i=0;i<seed%80;++i){z=z*1664525+1013904223;bytes.push_back(static_cast<uint8_t>(z>>23));}
    try{snmp_response(bytes,"ro",7);}catch(const std::exception&){}
    try{snmp_scoped_response(bytes,"ro",7,exact,false);++accepted_scoped;}catch(const std::exception&){}
    try{snmp_scoped_response(bytes,"ro",7,root,true);++accepted_scoped;}catch(const std::exception&){}
 }
 need(accepted_scoped==0,"all deterministic malformed datagrams denied in scoped GET and GETNEXT");
 // Independent exact selected-editor generation/consent publication gates.
 SnmpLiveTicket live(100);
 auto idle=live.idle_serial(98);need(idle==2&&live.valid(100),"fixed declaration deadline");
 auto op=live.begin(idle,99);need(op==3&&live.active(op,100)&&!live.idle_serial(99)&&!live.begin(idle,99),"one operation at a time");
 need(live.finish(op,100)&&!live.active(op,100)&&live.idle_serial(100)==4,"only exact joined completion");
 auto op2=live.begin(4,100);need(op2==5&&!live.finish(op,100)&&!live.active(op,100)&&live.active(op2,100),"stale queued result cannot finish newer read");
 need(!live.active(op2,101)&&!live.finish(op2,101)&&!live.idle_serial(101),"expiry denies late completion and repeat");
 live.revoke();need(!live.valid(1)&&!live.finish(op2,1)&&!live.begin(4,1),"sticky revoke even observed time returns");
 SnmpLiveTicket cancelled(100);auto active=cancelled.begin(cancelled.idle_serial(10),10);cancelled.revoke();need(active&&!cancelled.finish(active,11)&&!cancelled.active(active,11)&&!cancelled.idle_serial(11),"hide/stop exact ticket invalid before late finish");
 need(snmp_live_community_valid("owned")&&snmp_live_community_valid(std::string(128,'a'))&&!snmp_live_community_valid("")&&!snmp_live_community_valid(std::string(129,'x'))&&!snmp_live_community_valid("a\n"),"explicit bounded no-default community");
 for(unsigned mask=0;mask<64;++mask)need(snmp_live_finish_allowed(mask&1,mask&2,mask&4,mask&8,mask&16,mask&32)==(mask==15),"exact visible owner/report/operation, no stop/native cancellation");
 for(unsigned mask=0;mask<32;++mask)need(snmp_live_rows_allowed(mask&1,mask&2,mask&4,mask&8,mask&16)==(mask==11||mask==13),"rows only for exact accepted complete XOR capped and current lease");
 for(unsigned mask=0;mask<32;++mask)need(snmp_live_result_control_matches(mask&1,mask&2,mask&4,mask&8,mask&16)==(mask==31),"only tracked same-owner exact HWND/viewport/id/property result can clear");
 std::cout<<"PASS SNMP editor fixed lifetime one-use operation generation, late/revoke, 96 publication and 32 exact result-control wipe predicates\n";
 std::cout<<n<<" SNMP BER checks +4096 malformed datagrams each (legacy, scoped GET, scoped GETNEXT) passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
