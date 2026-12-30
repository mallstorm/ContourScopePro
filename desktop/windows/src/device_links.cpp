#include "contour/device_links.hpp"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <stdexcept>
#include <vector>
namespace contour {
namespace {
[[noreturn]] void invalid(){throw std::invalid_argument("Недопустимый адрес локального устройства");}
bool bad_byte(unsigned char c){return c<=32||c>=127||c=='\\';}
bool clean_wire(std::string_view s){return !s.empty()&&s.size()<=2048&&std::none_of(s.begin(),s.end(),bad_byte);}
std::optional<unsigned> decimal(std::string_view s){
    if(s.empty()||s.size()>5||(s.size()>1&&s.front()=='0'))return {};
    unsigned n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);if(ec!=std::errc{}||end!=s.data()+s.size())return {};return n;
}
std::optional<std::uint32_t> ipv4(std::string_view ip){
    std::uint32_t value=0;
    for(unsigned i=0;i<4;++i){
        auto at=ip.find('.');if((i==3)!=(at==std::string_view::npos))return {};
        auto piece=ip.substr(0,at);auto n=decimal(piece);if(!n||*n>255)return {};
        value=(value<<8)|*n;if(i<3)ip.remove_prefix(at+1);
    }return value;
}
int hex(char x){if(x>='0'&&x<='9')return x-'0';if(x>='a'&&x<='f')return x-'a'+10;if(x>='A'&&x<='F')return x-'A'+10;return -1;}
void valid_target(std::string_view s){
    if(!clean_wire(s)||s.front()!='/'||s.starts_with("//")||s.find('#')!=std::string_view::npos)invalid();
    auto q=s.find('?');for(std::size_t i=0;i<s.size();++i){
        if(s[i]!='%')continue;if(i+2>=s.size())invalid();auto a=hex(s[i+1]),b=hex(s[i+2]);if(a<0||b<0)invalid();
        auto c=(a<<4)|b;
        if(c<=31||c==127||c=='\\'||(i<q&&(c=='/'||c=='.'||c=='%'||c=='?'||c=='#')))invalid();
        i+=2;
    }
}
std::string normalize(std::string_view target){
    valid_target(target);
    auto q=target.find('?');auto path=target.substr(0,q);std::vector<std::string> parts;
    auto rest=path.substr(1);
    while(!rest.empty()){
        auto slash=rest.find('/');auto part=rest.substr(0,slash);
        if(part==".."){if(parts.empty())invalid();parts.pop_back();}
        else if(part!="."&&!part.empty())parts.emplace_back(part);
        else if(part.empty())invalid();
        if(slash==std::string_view::npos)break;rest.remove_prefix(slash+1);
    }
    std::string result="/";
    for(std::size_t i=0;i<parts.size();++i){if(i)result+='/';result+=parts[i];}
    if(path.size()>1&&path.back()=='/'&&result.back()!='/')result+='/';
    if(q!=std::string_view::npos)result+=target.substr(q);
    return result;
}
std::string ascii_trim(std::string_view s){while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);while(!s.empty()&&(s.back()==' '||s.back()=='\t'))s.remove_suffix(1);return std::string(s);}
std::string escaped(std::string_view s){
    std::string o;for(unsigned char c:s){if(c<32||c==127)throw std::invalid_argument("Недопустимый ID объекта DLNA");switch(c){case '&':o+="&amp;";break;case '<':o+="&lt;";break;case '>':o+="&gt;";break;case '"':o+="&quot;";break;case '\'':o+="&apos;";break;default:o+=static_cast<char>(c);}}return o;
}
}
bool local_device_ipv4(std::string_view host){auto n=ipv4(host);return n&&((*n>>24)==127||(*n>>24)==10||(*n>>20)==0xac1||(*n>>16)==0xc0a8||(*n>>16)==0xa9fe);}
std::string DeviceUrl::origin()const{return scheme+"://"+host+((port==(secure()?443:80))?std::string{}:":"+std::to_string(port));}
std::string DeviceUrl::string()const{return origin()+target;}
DeviceUrl local_device_url(std::string_view text){
    if(!clean_wire(text)||text.find('@')!=std::string_view::npos||text.find('#')!=std::string_view::npos)invalid();
    DeviceUrl out;std::size_t start=0;
    if(text.starts_with("http://")){out.scheme="http";out.port=80;start=7;}
    else if(text.starts_with("https://")){out.scheme="https";out.port=443;start=8;}else invalid();
    auto rest=text.substr(start);auto split=rest.find_first_of("/?");auto auth=rest.substr(0,split);
    auto colon=auth.find(':');auto host=auth.substr(0,colon);if(!local_device_ipv4(host))invalid();out.host=host;
    if(colon!=std::string_view::npos){auto n=decimal(auth.substr(colon+1));if(!n||!*n||*n>65535)invalid();out.port=static_cast<unsigned short>(*n);}
    if(split==std::string_view::npos)out.target="/";
    else if(rest[split]=='?')out.target=normalize("/"+std::string(rest.substr(split)));
    else out.target=normalize(rest.substr(split));
    return out;
}
DeviceUrl related_device_url(const DeviceUrl& base,std::string_view ref){
    auto canonical=local_device_url(base.string());if(canonical.scheme!=base.scheme||canonical.host!=base.host||canonical.port!=base.port||canonical.target!=base.target)invalid();
    if(!clean_wire(ref)||ref.find('#')!=std::string_view::npos||ref.find('@')!=std::string_view::npos||ref.starts_with("//"))invalid();
    DeviceUrl next;
    if(ref.starts_with("http://")||ref.starts_with("https://"))next=local_device_url(ref);
    else {
        if(ref.find(':')!=std::string_view::npos)invalid();
        auto path=base.target.substr(0,base.target.find('?'));
        auto target=ref.front()=='/'?std::string(ref):ref.front()=='?'?path+std::string(ref):path.substr(0,path.rfind('/')+1)+std::string(ref);
        next=local_device_url(base.origin()+target);
    }
    if(next.host!=base.host||(base.secure()&&!next.secure()))invalid();
    return next;
}
bool content_directory_service(std::string_view type){
    constexpr std::string_view prefix="urn:schemas-upnp-org:service:ContentDirectory:";
    return type.starts_with(prefix)&&type.size()==prefix.size()+1&&type.back()>='1'&&type.back()<='4';
}
std::string dlna_browse_xml(std::string_view type,std::string_view id,unsigned start,unsigned count){
    if(!content_directory_service(type)||id.empty()||id.size()>1024||count==0||count>100||start>100000)throw std::invalid_argument("Недопустимый запрос DLNA");
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:Browse xmlns:u=\""+std::string(type)+"\"><ObjectID>"+escaped(id)+"</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>*</Filter><StartingIndex>"+std::to_string(start)+"</StartingIndex><RequestedCount>"+std::to_string(count)+"</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>";
}
bool igd_device_type(std::string_view type)noexcept{return type=="urn:schemas-upnp-org:device:InternetGatewayDevice:1"||type=="urn:schemas-upnp-org:device:InternetGatewayDevice:2";}
static std::optional<SsdpAnnouncement> parse_ssdp_packet(std::string_view packet,std::string_view sender,bool igd){
    try{
        if(!local_device_ipv4(sender)||packet.size()>8192||!packet.starts_with("HTTP/1.1 200 ")||!packet.ends_with("\r\n\r\n"))return {};
        auto end=packet.find("\r\n");if(end==std::string_view::npos||end>128)return {};
        packet.remove_prefix(end+2);std::map<std::string,std::string> headers;
        while(!packet.empty()){
            end=packet.find("\r\n");if(end==std::string_view::npos)return {};
            if(!end){if(packet.size()!=2)return {};break;}
            auto line=packet.substr(0,end);packet.remove_prefix(end+2);auto colon=line.find(':');if(colon==std::string_view::npos||colon==0||colon>64)return {};
            auto name=std::string(line.substr(0,colon));for(char& c:name){if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'))return {};c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));}
            auto value=ascii_trim(line.substr(colon+1));if(value.size()>2048||std::any_of(value.begin(),value.end(),[](unsigned char c){return c<32||c>=127;}))return {};
            if(!headers.emplace(name,std::move(value)).second)return {};
            if(headers.size()>32)return {};
        }
        if(!headers.contains("location")||!headers.contains("st")||!headers.contains("usn"))return {};
        auto loc=local_device_url(headers.at("location"));if(loc.host!=sender)return {};
        auto st=headers.at("st");if(igd?!igd_device_type(st):(st!="upnp:rootdevice"&&!content_directory_service(st)))return {};
        auto usn=headers.at("usn");if(usn.empty()||usn.size()>512)return {};
        if(igd&&(!usn.starts_with("uuid:")||!usn.ends_with("::"+st)||loc.target.find('?')!=std::string::npos))return {};
        return SsdpAnnouncement{std::move(loc),headers["server"].substr(0,256),std::move(st),std::move(usn)};
    }catch(...){return {};}
}
std::optional<SsdpAnnouncement> parse_ssdp_response(std::string_view packet,std::string_view sender){return parse_ssdp_packet(packet,sender,false);}
std::optional<SsdpAnnouncement> parse_ssdp_igd_response(std::string_view packet,std::string_view sender){return parse_ssdp_packet(packet,sender,true);}
}
