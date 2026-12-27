#include "contour/mqtt_wire.hpp"
#include <algorithm>
#include <stdexcept>
namespace contour::mqtt {
namespace {
void require(bool v,const char* reason){if(!v)throw std::runtime_error(reason);}
void u16(Bytes& b,std::size_t n){require(n<=65535,"MQTT: поле слишком длинное");b.push_back(static_cast<std::uint8_t>(n>>8));b.push_back(static_cast<std::uint8_t>(n));}
void binary(Bytes& b,std::string_view s){u16(b,s.size());b.insert(b.end(),s.begin(),s.end());}
void utf(Bytes& b,std::string_view s){require(valid_utf8(s),"MQTT: некорректный UTF-8");binary(b,s);}
std::uint16_t read16(std::span<const std::uint8_t> b,std::size_t offset){require(offset<=b.size()&&b.size()-offset>=2,"MQTT: неполное поле");return static_cast<std::uint16_t>((b[offset]<<8)|b[offset+1]);}
Bytes packet(std::uint8_t h,Bytes b){require(b.size()<=max_body,"MQTT: пакет превышает 256 КиБ");Bytes prefix{h};std::size_t n=b.size();do{auto v=static_cast<std::uint8_t>(n%128);n/=128;prefix.push_back(v|(n?128:0));}while(n);b.insert(b.begin(),prefix.begin(),prefix.end());return b;}
}
bool valid_utf8(std::string_view s){
    if(s.size()>65535)return false;
    for(std::size_t i=0;i<s.size();){auto c=static_cast<unsigned char>(s[i++]);std::uint32_t cp=c;unsigned left=0;
        if(c>=0xc2&&c<=0xdf){cp=c&31;left=1;}else if(c>=0xe0&&c<=0xef){cp=c&15;left=2;}else if(c>=0xf0&&c<=0xf4){cp=c&7;left=3;}else if(c>=0x80)return false;
        auto count=left;if(s.size()-i<left)return false;while(left--){c=static_cast<unsigned char>(s[i++]);if((c&0xc0)!=0x80)return false;cp=(cp<<6)|(c&63);}
        if((count==1&&cp<0x80)||(count==2&&cp<0x800)||(count==3&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||cp==0||(cp>=0xfdd0&&cp<=0xfdef)||(cp&0xffff)>=0xfffe||cp<0x20||(cp>=0x7f&&cp<=0x9f))return false;
    }return true;
}
bool valid_topic(std::string_view s,bool filter){
    if(s.empty()||!valid_utf8(s))return false;
    for(std::size_t i=0;i<s.size();++i){char c=s[i];if(c!='+'&&c!='#')continue;if(!filter)return false;
        if(i&&s[i-1]!='/')return false;
        if(c=='#'&&i+1!=s.size())return false;
        if(c=='+'&&i+1<s.size()&&s[i+1]!='/')return false;
    }return true;
}
Bytes connect(std::string_view client,std::string_view user,std::string_view password){
    require(!client.empty()&&client.size()<=128,"MQTT: идентификатор от 1 до 128 байт");
    require(user.size()<=1024&&password.size()<=4096&&(!user.empty()||password.empty()),"MQTT: пароль требует имя пользователя");
    Bytes b;b.reserve(client.size()+user.size()+password.size()+32);utf(b,"MQTT");b.push_back(4);std::uint8_t flags=2;if(!user.empty())flags|=128;if(!password.empty())flags|=64;b.push_back(flags);u16(b,30);utf(b,client);
    if(!user.empty())utf(b,user);
    if(!password.empty())binary(b,password);
    return packet(0x10,std::move(b));
}
Bytes subscribe(std::uint16_t id,std::string_view filter){require(id&&valid_topic(filter,true),"MQTT: неверная подписка");Bytes b;u16(b,id);utf(b,filter);b.push_back(0);return packet(0x82,std::move(b));}
Bytes unsubscribe(std::uint16_t id,std::string_view filter){require(id&&valid_topic(filter,true),"MQTT: неверная подписка");Bytes b;u16(b,id);utf(b,filter);return packet(0xA2,std::move(b));}
Bytes publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain){require(valid_topic(topic,false)&&payload.size()<=max_body-2-topic.size(),"MQTT: неверная тема или размер");Bytes b;utf(b,topic);b.insert(b.end(),payload.begin(),payload.end());return packet(retain?0x31:0x30,std::move(b));}
Bytes ping(){return{0xc0,0};}Bytes disconnect(){return{0xe0,0};}
void Reader::feed(std::span<const std::uint8_t> b){require(b.size()<=max_body+5+65536-pending_.size(),"MQTT: предел входного буфера");pending_.insert(pending_.end(),b.begin(),b.end());}
std::optional<Packet> Reader::next(){
    if(pending_.size()<2)return std::nullopt;
    std::size_t n=0,factor=1,pos=1;bool ended=false;
    for(unsigned i=0;i<4;++i){if(pos==pending_.size())return std::nullopt;auto d=pending_[pos++];n+=(d&127)*factor;require(n<=max_body,"MQTT: пакет превышает предел");if(!(d&128)){require(i==0||(d&127)!=0,"MQTT: неканоническая длина");ended=true;break;}factor*=128;}
    require(ended,"MQTT: повреждённая длина");if(pending_.size()-pos<n)return std::nullopt;
    Packet r{pending_.front(),Bytes(pending_.begin()+pos,pending_.begin()+pos+n)};pending_.erase(pending_.begin(),pending_.begin()+pos+n);return r;
}
void connack(const Packet& p){
    require(p.header==0x20&&p.body.size()==2&&p.body[0]==0&&p.body[1]<=5,"MQTT: неверный CONNACK");
    switch(p.body[1]){case 0:return;case 1:throw std::runtime_error("MQTT: версия протокола отклонена");case 2:throw std::runtime_error("MQTT: имя клиента отклонено");case 3:throw std::runtime_error("MQTT: брокер недоступен");case 4:throw std::runtime_error("MQTT: неверный логин или пароль");default:throw std::runtime_error("MQTT: доступ запрещён");}
}
std::uint16_t suback(const Packet& p){require(p.header==0x90&&p.body.size()==3,"MQTT: неверный SUBACK");auto id=read16(p.body,0);require(id!=0,"MQTT: неверный id");require(p.body[2]==0,"MQTT: подписка QoS0 отклонена");return id;}
std::uint16_t unsuback(const Packet& p){require(p.header==0xb0&&p.body.size()==2,"MQTT: неверный UNSUBACK");auto id=read16(p.body,0);require(id!=0,"MQTT: неверный id");return id;}
Message message(const Packet& p){require((p.header&0xfe)==0x30,"MQTT: ожидался PUBLISH QoS0");auto len=read16(p.body,0);require(len&&len<=p.body.size()-2,"MQTT: неверная тема");std::string topic(p.body.begin()+2,p.body.begin()+2+len);require(valid_topic(topic,false),"MQTT: неверная тема сообщения");return{std::move(topic),Bytes(p.body.begin()+2+len,p.body.end()),(p.header&1)!=0};}
bool pingresp(const Packet& p){return p.header==0xd0&&p.body.empty();}
}
