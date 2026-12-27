#include "contour/rdp_endpoint.hpp"
#include <algorithm>
#include <charconv>
#include <stdexcept>
namespace contour {
namespace{
[[noreturn]] void invalid(){throw std::invalid_argument("RDP: неверный адрес или параметры подключения");}
std::string_view strip(std::string_view s){while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);while(!s.empty()&&(s.back()==' '||s.back()=='\t'))s.remove_suffix(1);return s;}
unsigned number(std::string_view s,unsigned cap){unsigned n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);if(s.empty()||ec!=std::errc{}||end!=s.data()+s.size()||n>cap)invalid();return n;}
bool digit(char c){return c>='0'&&c<='9';}
bool alpha(char c){return(c>='a'&&c<='z')||(c>='A'&&c<='Z');}
void numeric(std::string_view s){for(unsigned i=0;i<4;++i){auto p=s.find('.');if((p==std::string_view::npos)!=(i==3))invalid();auto part=s.substr(0,p);if(part.size()>3||(part.size()>1&&part.front()=='0'))invalid();number(part,255);if(i<3)s.remove_prefix(p+1);}}
}
RdpEndpoint rdp_endpoint(std::string_view raw,std::string_view port,std::string_view username,unsigned width,unsigned height){
    raw=strip(raw);port=strip(port);
    if(raw.empty()||raw.size()>253||username.size()>256||width<640||height<480||width>1920||height>1080)invalid();
    if(std::any_of(username.begin(),username.end(),[](unsigned char c){return c<32||c==127;}))invalid();
    std::string host(raw);for(char& c:host)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);
    if(host.back()=='.')host.pop_back();if(host.empty()||host=="onion"||host=="i2p"||host.ends_with(".onion")||host.ends_with(".i2p"))invalid();
    if(host.starts_with("0x")&&host.find('.')==std::string::npos)invalid();
    if(host.find("0x")!=std::string::npos){std::string_view v=host;bool numeric_like=true;while(!v.empty()){auto d=v.find('.');auto part=v.substr(0,d);if(part.starts_with("0x")){part.remove_prefix(2);if(part.empty()||std::any_of(part.begin(),part.end(),[](char c){return !digit(c)&&!(c>='a'&&c<='f');}))numeric_like=false;}else if(part.empty()||std::any_of(part.begin(),part.end(),[](char c){return !digit(c);}))numeric_like=false;if(d==std::string_view::npos)break;v.remove_prefix(d+1);}if(numeric_like)invalid();}
    if(std::all_of(host.begin(),host.end(),[](char c){return digit(c)||c=='.';}))numeric(host);
    else{
        std::string_view rest=host;
        while(!rest.empty()){
            auto p=rest.find('.');auto label=rest.substr(0,p);
            if(label.empty()||label.size()>63||label.front()=='-'||label.back()=='-'||std::any_of(label.begin(),label.end(),[](char c){return !alpha(c)&&!digit(c)&&c!='-';}))invalid();
            if(p==std::string_view::npos)break;rest.remove_prefix(p+1);if(rest.empty())invalid();
        }
    }
    auto n=port.empty()?3389u:number(port,65535);if(!n)invalid();return{host,static_cast<unsigned short>(n),std::string(username),width,height};
}
}
