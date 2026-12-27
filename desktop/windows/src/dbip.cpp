#include "contour/dbip.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
namespace contour {
namespace {
[[noreturn]] void invalid(const char* s){throw std::invalid_argument(s);}
bool utf8_ok(std::string_view text){
    for(size_t i=0;i<text.size();){unsigned char c=text[i++];unsigned n=0;std::uint32_t cp=0;
        if(c<128){if(c==0||c==127||(c<32&&c!='\r'&&c!='\n'&&c!='\t'))return false;continue;}
        if(c>=0xc2&&c<=0xdf){n=1;cp=c&31;}else if(c>=0xe0&&c<=0xef){n=2;cp=c&15;}else if(c>=0xf0&&c<=0xf4){n=3;cp=c&7;}else return false;
        if(i+n>text.size())return false;for(unsigned j=0;j<n;++j){unsigned char b=text[i++];if((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&63);}
        if((n==2&&cp<0x800)||(n==3&&cp<0x10000)||(cp>=0xd800&&cp<=0xdfff)||cp>0x10ffff||(cp>=0x80&&cp<=0x9f))return false;
    }return true;
}
std::string clean(std::string text,size_t limit=512){
    if(text.size()>limit||!utf8_ok(text))invalid("DB-IP: некорректный UTF-8 или длинное поле");for(char& c:text)if(c=='\r'||c=='\n'||c=='\t')c=' ';return trim(text);
}
std::string code(std::string s){s=clean(std::move(s),2);for(char& c:s)if(c>='a'&&c<='z')c-=32;if(!s.empty()&&(s.size()!=2||std::any_of(s.begin(),s.end(),[](char c){return c<'A'||c>'Z';})))invalid("DB-IP: код страны/континента");return s;}
std::optional<double> coordinate(std::string value,double lo,double hi){
    value=clean(std::move(value),32);if(value.empty())return {};double n=0;auto [p,e]=std::from_chars(value.data(),value.data()+value.size(),n,std::chars_format::general);
    if(e!=std::errc{}||p!=value.data()+value.size()||!std::isfinite(n)||n<lo||n>hi)invalid("DB-IP: неверные координаты");return n;
}
}
DbIpKey dbip_key(const std::string& text){
    if(text.empty()||text.size()>64||text.find_first_of("/% \t\r\n")!=std::string::npos)invalid("DB-IP: ожидается одиночный IPv4/IPv6");
    DbIpKey key;if(text.find(':')==std::string::npos){key.family=4;auto v=Subnet4::ip(text);for(int i=0;i<4;++i)key.bytes[i]=static_cast<unsigned char>(v>>(24-i*8));}
    else{key.family=6;key.bytes=Subnet6::parse(text).address;}return key;
}
std::string DbIpKey::text()const{if(family==4){std::uint32_t value=0;for(int i=0;i<4;++i)value=(value<<8)|bytes[i];return Subnet4::text(value);}if(family==6)return Subnet6::text(bytes);return {};}
std::optional<std::vector<std::string>> dbip_csv_record(std::istream& input){
    std::vector<std::string> fields;std::string field;size_t count=0;bool started=false,quoted=false,closed=false;
    auto finish_field=[&]{if(fields.size()>=16)invalid("DB-IP: слишком много полей");fields.push_back(std::move(field));field.clear();quoted=false;closed=false;};
    for(;;){int v=input.get();if(v==std::char_traits<char>::eof()){
        if(input.bad()||(!input.eof()&&input.fail()))throw std::runtime_error("DB-IP: ошибка чтения файла");if(quoted)invalid("DB-IP: незакрытые кавычки");if(!started&&fields.empty()&&field.empty())return {};
        finish_field();return fields;}
        started=true;if(++count>16384)invalid("DB-IP: строка более 16 КиБ");char c=static_cast<char>(v);
        if(quoted){if(c=='"'){if(input.peek()=='"'){input.get();if(++count>16384)invalid("DB-IP: строка более 16 КиБ");field+='"';}else{quoted=false;closed=true;}}else field+=c;continue;}
        if(c==','||c=='\r'||c=='\n'){finish_field();if(c==',')continue;if(c=='\r'&&input.peek()=='\n')input.get();return fields;}
        if(closed)invalid("DB-IP: текст после закрывающей кавычки");
        if(c=='"'){if(fields.empty()&&field=="\xef\xbb\xbf")field.clear();if(!field.empty())invalid("DB-IP: кавычка внутри поля");quoted=true;continue;}
        field+=c;
    }
}
bool dbip_header(DbIpKind kind,const std::vector<std::string>& f){
    if(f.size()!=(kind==DbIpKind::city?8:4))return false;
    auto first=f[0];if(first.starts_with("\xef\xbb\xbf"))first.erase(0,3);return first=="ip_start"&&f[1]=="ip_end"&&(kind==DbIpKind::city?f[2]=="continent":f[2]=="asn"||f[2]=="as_number");
}
DbIpRow dbip_row(DbIpKind kind,std::vector<std::string> f){
    if(f.size()!=(kind==DbIpKind::city?8:4))invalid("DB-IP Lite: ожидаются 8 полей City или 4 поля ASN");
    if(f[0].starts_with("\xef\xbb\xbf"))f[0].erase(0,3);DbIpRow row;row.first=dbip_key(clean(std::move(f[0]),64));row.last=dbip_key(clean(std::move(f[1]),64));
    if(row.first.family!=row.last.family||row.last.bytes<row.first.bytes)invalid("DB-IP: неверный диапазон");
    if(kind==DbIpKind::city){row.continent=code(std::move(f[2]));row.country=code(std::move(f[3]));
        row.region=clean(std::move(f[4]));row.city=clean(std::move(f[5]));row.latitude=coordinate(std::move(f[6]),-90,90);row.longitude=coordinate(std::move(f[7]),-180,180);
        if(!row.latitude||!row.longitude){row.latitude.reset();row.longitude.reset();}
        if(row.country.empty()||row.country=="ZZ"){row.latitude.reset();row.longitude.reset();}
    }else{auto value=clean(std::move(f[2]),24);std::uint32_t n=0;auto [p,e]=std::from_chars(value.data(),value.data()+value.size(),n);
        if(e!=std::errc{}||p!=value.data()+value.size()||value.empty())invalid("DB-IP: неверный ASN");if(n)row.asn=n;row.provider=clean(std::move(f[3]),1024);if(!n)row.provider.clear();}
    return row;
}
std::vector<std::string> dbip_months(unsigned year,unsigned month){
    if(year<2000||year>9999||month<1||month>12)invalid("Неверный месяц DB-IP");std::vector<std::string> out;
    for(unsigned i=0;i<4;++i){out.push_back(std::to_string(year)+"-"+(month<10?"0":"")+std::to_string(month));if(month==1){--year;month=12;}else --month;}return out;
}
std::vector<std::string> dbip_cidrs(const DbIpRow& row){
    if(row.first.family!=row.last.family||(row.first.family!=4&&row.first.family!=6)||row.first.bytes>row.last.bytes)invalid("Некорректный диапазон DB-IP");
    const int bytes=row.first.family==4?4:16,bits=bytes*8;DbIpKey first=row.first;std::vector<std::string> out;
    auto ending=[&](const DbIpKey& key,int host){auto end=key;for(int n=0;n<host;++n)end.bytes[bytes-1-n/8]|=static_cast<unsigned char>(1u<<(n%8));return end;};
    while(first.bytes<=row.last.bytes){
        int zeros=0;while(zeros<bits&&!(first.bytes[bytes-1-zeros/8]&(1u<<(zeros%8))))++zeros;
        auto end=ending(first,zeros);while(end.bytes>row.last.bytes){--zeros;end=ending(first,zeros);}
        out.push_back(first.text()+"/"+std::to_string(bits-zeros));if(out.size()>256)invalid("Слишком много CIDR");
        if(end.bytes==row.last.bytes)break;first=end;for(int i=bytes-1;i>=0;--i){if(++first.bytes[i]!=0)break;}
    }return out;
}
bool dbip_ordered(const DbIpRow& previous,const DbIpRow& current){if(previous.first.family!=current.first.family)return previous.first.family<current.first.family;return previous.last.bytes<current.first.bytes;}
}
