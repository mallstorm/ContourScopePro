#include "contour/mdns_wire.hpp"
#include <algorithm>
#include <stdexcept>
#include <set>
#include <map>
#include <string_view>
namespace contour {
namespace{
[[noreturn]] void malformed(){throw std::invalid_argument("mDNS: некорректный или слишком большой ответ");}
using Bytes=std::span<const std::uint8_t>;
std::uint16_t u16(Bytes b,std::size_t at){if(at>b.size()||b.size()-at<2)malformed();return static_cast<std::uint16_t>((b[at]<<8)|b[at+1]);}
std::uint32_t u32(Bytes b,std::size_t at){return (static_cast<std::uint32_t>(u16(b,at))<<16)|u16(b,at+2);}
void put16(std::vector<std::uint8_t>& b,std::uint16_t v){b.push_back(v>>8);b.push_back(v&255);}
char lower_ascii(char c){return c>='A'&&c<='Z'?static_cast<char>(c+32):c;}
bool eq(const DnsName& a,const DnsName& b){return mdns_key(a)==mdns_key(b);}
bool suffix(const DnsName& n,const DnsName& tail){return n.size()>=tail.size()&&eq(DnsName(n.end()-static_cast<std::ptrdiff_t>(tail.size()),n.end()),tail);}
DnsName decode(Bytes b,std::size_t& pos){
    DnsName out;std::set<std::size_t> seen;auto at=pos;std::size_t expanded=1;bool jumped=false;
    for(unsigned steps=0;steps<128;++steps){
        if(at>=b.size()||!seen.insert(at).second)malformed();
        auto n=b[at++];
        if(!n){if(!jumped)pos=at;return out;}
        if((n&0xc0)==0xc0){
            if(at>=b.size())malformed();auto pointer=static_cast<std::size_t>(((n&63)<<8)|b[at++]);
            // Compression points backward in a valid DNS message.
            if(pointer>=at-2||pointer<12)malformed();if(!jumped){pos=at;jumped=true;}at=pointer;continue;
        }
        if((n&0xc0)||n>63||n>b.size()-at||(expanded+=n+1)>255||out.size()>=127)malformed();
        out.emplace_back(reinterpret_cast<const char*>(b.data()+at),n);at+=n;
    }malformed();
}
void validate(const DnsName& n){std::size_t len=1;if(n.empty())malformed();for(const auto& l:n){if(l.empty()||l.size()>63||(len+=l.size()+1)>255)malformed();}}
bool service_type(const DnsName& n){if(n.size()!=3||n[0].size()<2||n[0][0]!='_'||!eq({n[2]},{"local"}))return false;
    auto protocol=mdns_key({n[1]});if(protocol!=mdns_key({"_tcp"})&&protocol!=mdns_key({"_udp"}))return false;
    for(unsigned char c:n[0])if(!(c=='_'||c=='-'||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')))return false;return true;}
}
DnsName mdns_type(std::string_view dotted){
    if(dotted.empty()||dotted.size()>254)malformed();if(dotted.back()=='.')dotted.remove_suffix(1);
    DnsName out;while(!dotted.empty()){auto at=dotted.find('.');auto label=dotted.substr(0,at);if(label.empty())malformed();for(unsigned char c:label)if(c<33||c>126||c=='\\')malformed();out.emplace_back(label);
        if(at==std::string_view::npos)break;dotted.remove_prefix(at+1);if(dotted.empty())malformed();}
    validate(out);
    if(!service_type(out)&&!eq(out,{"_services","_dns-sd","_udp","local"}))malformed();return out;
}
std::string mdns_key(const DnsName& n){std::string out;for(const auto& label:n){out.push_back(static_cast<char>(label.size()));for(char c:label)out+=lower_ascii(c);}return out;}
std::string mdns_display(const DnsName& n){
    std::string out;auto escaped=[&](unsigned char c){out+='\\';out+=static_cast<char>('0'+c/100);out+=static_cast<char>('0'+(c/10)%10);out+=static_cast<char>('0'+c%10);};
    for(const auto& label:n){
        if(!out.empty())out+='.';
        for(std::size_t i=0;i<label.size();){
            auto c=static_cast<unsigned char>(label[i]);if(c<128){++i;if(c=='.'||c=='\\'){out+='\\';out+=static_cast<char>(c);}else if(c<32||c==127)escaped(c);else out+=static_cast<char>(c);continue;}
            unsigned code=0,count=0,min=0;if(c>=0xc2&&c<=0xdf){code=c&31;count=2;min=0x80;}else if(c>=0xe0&&c<=0xef){code=c&15;count=3;min=0x800;}else if(c>=0xf0&&c<=0xf4){code=c&7;count=4;min=0x10000;}
            bool valid=count&&count<=label.size()-i;if(valid)for(unsigned j=1;j<count;j++){auto b=static_cast<unsigned char>(label[i+j]);if((b&0xc0)!=0x80){valid=false;break;}code=(code<<6)|(b&63);}
            valid=valid&&code>=min&&code<=0x10ffff&&!(code>=0xd800&&code<=0xdfff)&&!(code>=0x80&&code<=0x9f)&&!(code>=0x202a&&code<=0x202e)&&!(code>=0x2066&&code<=0x2069)&&code!=0x200e&&code!=0x200f;
            if(valid){out.append(label,i,count);i+=count;}else{escaped(c);++i;}
        }
    }return out;
}
std::vector<std::uint8_t> mdns_ptr_query(const DnsName& n,std::uint16_t id){
    validate(n);if(!id||(!service_type(n)&&!eq(n,{"_services","_dns-sd","_udp","local"})))malformed();
    std::vector<std::uint8_t> out;put16(out,id);put16(out,0);put16(out,1);for(int i=0;i<3;i++)put16(out,0);
    for(const auto& l:n){out.push_back(static_cast<std::uint8_t>(l.size()));out.insert(out.end(),l.begin(),l.end());}out.push_back(0);put16(out,12);put16(out,1);return out;
}
DnsSdResponse mdns_response(Bytes b,std::uint16_t expected_id,const DnsName& expected_question){
    if(b.size()<12||b.size()>65535||!expected_id||u16(b,0)!=expected_id)malformed();
    auto flags=u16(b,2),qd=u16(b,4),an=u16(b,6),ns=u16(b,8),ar=u16(b,10);
    if(!(flags&0x8000)||(flags&0x780f)||(flags&0x0200)||qd!=1||static_cast<unsigned>(an)+ns+ar>256)malformed();
    DnsSdResponse r;r.id=expected_id;std::size_t pos=12;auto q=decode(b,pos);
    if(!eq(q,expected_question)||u16(b,pos)!=12||(u16(b,pos+2)&0x7fff)!=1)malformed();pos+=4;r.questions.push_back(std::move(q));
    for(unsigned i=0;i<static_cast<unsigned>(an)+ns+ar;++i){
        DnsSdRecord record;record.name=decode(b,pos);auto type=u16(b,pos),cls=u16(b,pos+2);record.type=type;record.ttl=u32(b,pos+4);auto size=u16(b,pos+8);pos+=10;
        if(pos>b.size()||size>b.size()-pos)malformed();auto end=pos+size;
        if((cls&0x7fff)==1&&record.ttl&&i<an+ns+ar&&!(i>=an&&i<an+ns)){
            if(type==12){record.target=decode(b,pos);if(pos!=end||record.target.empty())malformed();}
            else if(type==33){if(size<7)malformed();record.port=u16(b,pos+4);pos+=6;record.target=decode(b,pos);if(pos!=end||!record.port||record.target.empty())malformed();}
            else if(type==1||type==28){auto n=type==1?4u:16u;if(size!=n)malformed();std::copy_n(b.begin()+static_cast<std::ptrdiff_t>(pos),n,record.address.begin());record.address_size=n;}
            else if(type==16){ // Validate TXT framing; never retain potentially sensitive contents.
                auto p=pos;while(p<end){auto n=b[p++];if(n>end-p)malformed();p+=n;}
            }
            if(type==12||type==33||type==1||type==28)r.records.push_back(std::move(record));
        }pos=end;
    }
    if(pos!=b.size())malformed();return r;
}
std::vector<DnsSdService> mdns_services(const std::vector<DnsSdRecord>& records,const std::vector<DnsName>& allowed){
    if(records.size()>4096||allowed.size()>32)malformed();std::vector<DnsSdService> out;std::set<std::string> emitted;
    for(const auto& ptr:records){if(ptr.type!=12||!ptr.ttl||!service_type(ptr.name)||ptr.target.size()!=ptr.name.size()+1||!suffix(ptr.target,ptr.name)||
        std::none_of(allowed.begin(),allowed.end(),[&](const auto& t){return eq(t,ptr.name);}))continue;
        const auto key=mdns_key(ptr.target);if(!emitted.insert(key).second)continue;
        DnsSdService service;service.type=ptr.name;service.instance=ptr.target;
        bool ambiguous=false;
        for(const auto& srv:records)if(srv.type==33&&srv.ttl&&eq(srv.name,ptr.target)&&srv.port&&suffix(srv.target,{"local"})&&srv.target.size()>=2){
            if(service.port&&(service.port!=srv.port||!eq(service.target,srv.target)))ambiguous=true;
            else{service.target=srv.target;service.port=srv.port;}
        }
        if(ambiguous){service.target.clear();service.port=0;}
        if(service.port)for(const auto& a:records)if(a.type==1&&a.ttl&&a.address_size==4&&eq(a.name,service.target)){
            auto ip=std::to_string(a.address[0])+"."+std::to_string(a.address[1])+"."+std::to_string(a.address[2])+"."+std::to_string(a.address[3]);
            if(std::find(service.ipv4.begin(),service.ipv4.end(),ip)==service.ipv4.end()&&service.ipv4.size()<16)service.ipv4.push_back(std::move(ip));
        }if(out.size()>=512)break;out.push_back(std::move(service));
    }return out;
}
}
