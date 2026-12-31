#include "contour/snmp.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace contour {
namespace {
using B=std::vector<std::uint8_t>;using V=std::span<const std::uint8_t>;
// Bounded temporary community-bearing encoder buffers are wiped on every
// exit. The caller owns/wipes the returned packet.
void wipe_bytes(void* data,std::size_t n)noexcept{auto* bytes=static_cast<volatile unsigned char*>(data);while(n--)*bytes++=0;}
struct WipeVector{B& value;~WipeVector(){if(!value.empty())wipe_bytes(value.data(),value.size());}};

void append(B& x,const B& y){x.insert(x.end(),y.begin(),y.end());}
B tlv(unsigned tag,V data){if(data.size()>65535)throw std::invalid_argument("SNMP BER limit");B out{static_cast<std::uint8_t>(tag)};auto n=data.size();
    if(n<128)out.push_back(static_cast<std::uint8_t>(n));else if(n<=255){out.push_back(0x81);out.push_back(static_cast<std::uint8_t>(n));}else{out.push_back(0x82);out.push_back(static_cast<std::uint8_t>(n>>8));out.push_back(static_cast<std::uint8_t>(n));}
    out.insert(out.end(),data.begin(),data.end());return out;}
B number(std::uint32_t x){B b;do{b.insert(b.begin(),static_cast<std::uint8_t>(x));x>>=8;}while(x);if(b[0]&128)b.insert(b.begin(),0);return tlv(2,b);}
void base128(B& b,std::uint64_t v){B out{static_cast<std::uint8_t>(v&127)};while((v>>=7)!=0)out.insert(out.begin(),static_cast<std::uint8_t>((v&127)|128));append(b,out);}
void oid_valid(const SnmpOid& o){if(o.size()<2||o.size()>128||o[0]>2||(o[0]<2&&o[1]>39))throw std::invalid_argument("Некорректный OID");}
B oid_bytes(const SnmpOid& o){oid_valid(o);B b;base128(b,std::uint64_t(o[0])*40+o[1]);for(std::size_t i=2;i<o.size();++i)base128(b,o[i]);return tlv(6,b);}
void community_valid(std::string_view c){if(c.empty()||c.size()>128||std::any_of(c.begin(),c.end(),[](unsigned char ch){return ch<32||ch==127;}))throw std::invalid_argument("SNMP: community 1–128 байт без управляющих символов");}
struct Reader{
 V bytes;std::size_t pos=0;
 bool done()const{return pos==bytes.size();}
 std::uint8_t peek()const{if(done())throw std::invalid_argument("SNMP BER incomplete");return bytes[pos];}
 std::uint8_t byte(){auto b=peek();++pos;return b;}
 V take(unsigned expected){if(byte()!=expected)throw std::invalid_argument("SNMP BER tag");auto n=std::size_t(byte());if(n&128){auto count=n&127;if(!count||count>2)throw std::invalid_argument("SNMP BER length");n=0;for(std::size_t i=0;i<count;++i){auto b=byte();if(i==0&&!b)throw std::invalid_argument("SNMP BER length");n=n*256+b;}if(n<128)throw std::invalid_argument("SNMP BER length");}
    if(n>bytes.size()-pos)throw std::invalid_argument("SNMP BER truncated");auto v=bytes.subspan(pos,n);pos+=n;return v;}
 void exact()const{if(!done())throw std::invalid_argument("SNMP BER trailing content");}
};
std::uint64_t unsigned_value(V v,unsigned bits){if(v.empty()||v.size()>bits/8+1||(v.size()>1&&v[0]==0&&!(v[1]&128))||(v[0]&128)||(v.size()==bits/8+1&&v[0]!=0))throw std::invalid_argument("SNMP unsigned integer");
    std::uint64_t n=0;for(auto x:v)n=(n<<8)|x;return n;}
std::int32_t signed_value(V v){if(v.empty()||v.size()>4||(v.size()>1&&((v[0]==0&&!(v[1]&128))||(v[0]==255&&(v[1]&128)))))throw std::invalid_argument("SNMP Integer32");
    std::uint32_t out=(v[0]&128)?0xffffffffu:0;for(auto x:v)out=(out<<8)|x;return static_cast<std::int32_t>(out);}
SnmpOid decode_oid(V v){SnmpOid out;std::uint64_t value=0;unsigned count=0;for(auto b:v){if(!count&&b==128)throw std::invalid_argument("OID noncanonical");if(++count>5)throw std::invalid_argument("OID arc limit");value=(value<<7)|(b&127);if(!(b&128)){
        if(out.empty()){auto first=value<40?0u:value<80?1u:2u;auto second=value-40*first;if(second>0xffffffffull)throw std::invalid_argument("OID second arc");out={first,static_cast<std::uint32_t>(second)};}
        else{if(value>0xffffffffull||out.size()>=128)throw std::invalid_argument("OID arc limit");out.push_back(static_cast<std::uint32_t>(value));}
        value=0;count=0;
    }}if(count)throw std::invalid_argument("OID truncated");oid_valid(out);return out;}
std::string octets(V v){if(v.size()>1024)v=v.first(1024);if(std::all_of(v.begin(),v.end(),[](auto c){return c>=32&&c<127;}))return std::string(reinterpret_cast<const char*>(v.data()),v.size());
    static const char h[]="0123456789ABCDEF";std::string r="HEX ";for(auto c:v){r+=h[c>>4];r+=h[c&15];}return r;}
}
SnmpOid snmp_oid(std::string_view text){if(text.starts_with('.'))text.remove_prefix(1);if(text.empty()||text.size()>1600||text.ends_with('.'))throw std::invalid_argument("Некорректный OID");SnmpOid out;
    while(!text.empty()){auto dot=text.find('.');auto part=text.substr(0,dot);std::uint32_t n=0;auto [p,ec]=std::from_chars(part.data(),part.data()+part.size(),n);
        if(part.empty()||ec!=std::errc{}||p!=part.data()+part.size()||out.size()>=128)throw std::invalid_argument("Некорректный OID");out.push_back(n);if(dot==std::string_view::npos)break;text.remove_prefix(dot+1);}oid_valid(out);return out;}
std::string snmp_oid_text(const SnmpOid& oid){oid_valid(oid);std::string out;for(auto x:oid){if(!out.empty())out+='.';out+=std::to_string(x);}return out;}
bool snmp_in_branch(const SnmpOid& root,const SnmpOid& value){return value.size()>=root.size()&&std::equal(root.begin(),root.end(),value.begin());}
B snmp_query(std::string_view community,std::uint32_t id,const SnmpOid& oid,bool next){
    community_valid(community);if(id>0x7fffffffu)throw std::invalid_argument("SNMP request ID");auto var=oid_bytes(oid);append(var,tlv(5,{}));auto binding=tlv(0x30,var);auto list=tlv(0x30,binding);
    auto pdu=number(id);append(pdu,number(0));append(pdu,number(0));append(pdu,list);
    auto version=number(1);auto auth=tlv(4,{reinterpret_cast<const std::uint8_t*>(community.data()),community.size()});WipeVector clear_auth{auth};auto request=tlv(next?0xa1:0xa0,pdu);
    B msg;msg.reserve(version.size()+auth.size()+request.size());WipeVector clear_msg{msg};append(msg,version);append(msg,auth);append(msg,request);return tlv(0x30,msg);}
static SnmpValue decode_response(V packet,std::string_view community,std::uint32_t id,bool strict){
    community_valid(community);if(packet.size()>65507)throw std::invalid_argument("SNMP packet limit");Reader outer{packet};Reader message{outer.take(0x30)};outer.exact();
    if(signed_value(message.take(2))!=1)throw std::invalid_argument("Не SNMP v2c");auto auth=message.take(4);if(auth.size()!=community.size()||!std::equal(auth.begin(),auth.end(),reinterpret_cast<const std::uint8_t*>(community.data())))throw std::invalid_argument("SNMP: community ответа не совпало");
    Reader pdu{message.take(0xa2)};message.exact();if(signed_value(pdu.take(2))!=static_cast<std::int32_t>(id))throw std::invalid_argument("SNMP: другой request-id");
    auto error=signed_value(pdu.take(2));auto index=signed_value(pdu.take(2));if(error||index)throw std::runtime_error("SNMP: устройство вернуло ошибку "+std::to_string(error));
    Reader list{pdu.take(0x30)};pdu.exact();Reader item{list.take(0x30)};list.exact();SnmpValue result;result.oid=decode_oid(item.take(6));auto tag=item.peek();auto value=item.take(tag);item.exact();
    switch(tag){case 2:result.type="Integer32";result.value=std::to_string(signed_value(value));break;
    case 4:if(strict&&value.size()>1024)throw std::invalid_argument("SNMP: значение слишком велико");result.type="OctetString";result.value=octets(value);break;
    case 5:if(strict)throw std::invalid_argument("SNMP NULL placeholder");if(!value.empty())throw std::invalid_argument("SNMP NULL");result.type="Null";result.value="—";break;
    case 6:result.type="OID";result.value=snmp_oid_text(decode_oid(value));break;
    case 0x40:if(value.size()!=4)throw std::invalid_argument("SNMP IP address");result.type="IPv4";result.value=std::to_string(value[0])+"."+std::to_string(value[1])+"."+std::to_string(value[2])+"."+std::to_string(value[3]);break;
    case 0x41:case 0x42:case 0x43:case 0x46:result.type=tag==0x41?"Counter32":tag==0x42?"Gauge32":tag==0x43?"TimeTicks":"Counter64";result.value=std::to_string(unsigned_value(value,tag==0x46?64:32));if(tag==0x43)result.value+=" × 0,01 с";break;
    case 0x80:case 0x81:case 0x82:if(!value.empty())throw std::invalid_argument("SNMP exception");result.end=true;result.type=tag==0x80?"noSuchObject":tag==0x81?"noSuchInstance":"endOfMibView";result.value="—";break;
    default:if(strict)throw std::invalid_argument("SNMP: неподдерживаемый тип");result.type="BER tag "+std::to_string(tag);result.value=octets(value);break;}return result;}
SnmpValue snmp_response(V packet,std::string_view community,std::uint32_t id){return decode_response(packet,community,id,false);}
SnmpValue snmp_scoped_response(V packet,std::string_view community,std::uint32_t id,const SnmpOid& requested,bool walk){
    if(!id||id>0x7fffffffu)throw std::invalid_argument("SNMP request ID");
    auto value=decode_response(packet,community,id,true);
    struct WipeOnFailure{SnmpValue& value;bool keep=false;~WipeOnFailure(){if(!keep){if(!value.value.empty())wipe_bytes(value.value.data(),value.value.size());if(!value.oid.empty())wipe_bytes(value.oid.data(),value.oid.size()*sizeof(std::uint32_t));}}} guard{value};

    if(value.end){
        if(value.oid!=requested||(walk?value.type!="endOfMibView":value.type!="noSuchObject"&&value.type!="noSuchInstance"))throw std::invalid_argument("SNMP: неверное исключение для запроса");
    }else if(walk?value.oid<=requested:value.oid!=requested)throw std::invalid_argument("SNMP: неверный OID ответа");
    guard.keep=true;return value;
}
}
