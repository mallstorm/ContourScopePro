#include "contour/seo.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
namespace contour {
namespace {
std::string lowercase(std::string_view s){std::string r(s);std::transform(r.begin(),r.end(),r.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return r;}
bool space(char c){return std::isspace(static_cast<unsigned char>(c))!=0;}
bool namechar(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='-'||c=='_'||c==':';}
void append_utf8(std::string& out,unsigned c){
    if(c>0x10ffff||c==0||(c>=0xd800&&c<=0xdfff))return;
    if(c<0x80)out+=static_cast<char>(c);else if(c<0x800){out+=static_cast<char>(0xc0|(c>>6));out+=static_cast<char>(0x80|(c&63));}
    else if(c<0x10000){out+=static_cast<char>(0xe0|(c>>12));out+=static_cast<char>(0x80|((c>>6)&63));out+=static_cast<char>(0x80|(c&63));}
    else {out+=static_cast<char>(0xf0|(c>>18));out+=static_cast<char>(0x80|((c>>12)&63));out+=static_cast<char>(0x80|((c>>6)&63));out+=static_cast<char>(0x80|(c&63));}
}
std::string decode(std::string_view raw,std::size_t cap=8192){
    std::string out;out.reserve(std::min<std::size_t>(raw.size(),cap));
    for(std::size_t i=0;i<raw.size()&&out.size()<cap;++i){
        if(raw[i]=='&'){auto j=raw.find(';',i+1);if(j!=std::string_view::npos&&j-i<=12){
            auto token=raw.substr(i+1,j-i-1);unsigned cp=0;
            if(token=="amp")cp='&';else if(token=="quot")cp='"';else if(token=="apos")cp='\'';else if(token=="lt")cp='<';else if(token=="gt")cp='>';else if(token=="nbsp")cp=' ';
            else if(token.starts_with("#")){token.remove_prefix(1);int base=10;if(token.starts_with("x")||token.starts_with("X")){token.remove_prefix(1);base=16;}auto n=std::from_chars(token.data(),token.data()+token.size(),cp,base);if(n.ec!=std::errc{}||n.ptr!=token.data()+token.size())cp=0;}
            if(cp){append_utf8(out,cp);i=j;continue;}
        }}
        out+=raw[i];
    }
    return out;
}
std::string clean(std::string s){
    // Preserve real UTF-8; never put invalid bytes in JSON/report storage.
    std::string out;bool pending=false;for(unsigned char c:s){if(c<=32||c==127){pending=!out.empty();continue;}if(pending){out+=' ';pending=false;}out+=static_cast<char>(c);}
    try{(void)Json(out).dump();}catch(...){return {};}
    return out;
}
std::size_t chars(const std::string& s){return std::count_if(s.begin(),s.end(),[](unsigned char c){return (c&0xc0)!=0x80;});}
bool token_has(std::string value,std::string token){std::replace(value.begin(),value.end(),',',' ');std::istringstream in(lowercase(value));std::string v;while(in>>v)if(v==token)return true;return false;}
struct Tag {std::string name;std::map<std::string,std::string> attrs;bool closing=false;std::size_t end{};};
std::optional<Tag> tag(std::string_view html,std::size_t at){
    Tag t;std::size_t i=at+1;if(i>=html.size())return {};
    if(html[i]=='/'){t.closing=true;++i;}if(i>=html.size()||!std::isalpha(static_cast<unsigned char>(html[i])))return {};
    auto begin=i;while(i<html.size()&&namechar(html[i]))++i;t.name=lowercase(html.substr(begin,i-begin));
    while(i<html.size()&&i-at<=65536){
        while(i<html.size()&&space(html[i]))++i;if(i>=html.size())break;
        if(html[i]=='>'){t.end=i+1;return t;}if(html[i]=='/'||html[i]==' '){++i;continue;}if(html[i]=='<')return {};
        begin=i;while(i<html.size()&&!space(html[i])&&html[i]!='='&&html[i]!='>'&&html[i]!='<'&&html[i]!='/')++i;
        if(i==begin){++i;continue;}auto key=lowercase(html.substr(begin,i-begin));while(i<html.size()&&space(html[i]))++i;std::string value;
        if(i<html.size()&&html[i]=='='){++i;while(i<html.size()&&space(html[i]))++i;if(i>=html.size())break;
            if(html[i]=='"'||html[i]=='\''){char q=html[i++];begin=i;auto end=html.find(q,i);if(end==std::string_view::npos||end-at>65536)return {};i=end+1;value=decode(html.substr(begin,end-begin));}
            else{begin=i;while(i<html.size()&&!space(html[i])&&html[i]!='>'&&html[i]!='<')++i;value=decode(html.substr(begin,i-begin));}
        }
        if(t.attrs.size()<64&&key.size()<=128)t.attrs.try_emplace(std::move(key),std::move(value));
    }
    return {};
}
std::string attr(const Tag& t,const std::string& k){auto i=t.attrs.find(k);return i==t.attrs.end()?std::string{}:i->second;}
std::optional<std::string> normalize_path(std::string_view raw){
    if(raw.empty()||raw[0]!='/'||raw.size()>2048||raw.find('?')!=std::string_view::npos)return {};
    std::vector<std::string> parts;std::size_t i=1;
    while(i<=raw.size()){auto j=raw.find('/',i);if(j==std::string_view::npos)j=raw.size();auto part=std::string(raw.substr(i,j-i));
        // Percent-encoded path separators/dots are conservatively not followed;
        // server-specific normalization is not assumed.
        auto low=lowercase(part);
        if(low.find("%2f")!=std::string::npos||low.find("%5c")!=std::string::npos||low.find("%2e")!=std::string::npos||low.find("%00")!=std::string::npos)return {};
        if(part==".."){if(!parts.empty())parts.pop_back();}else if(part!=".")parts.push_back(part);
        if(j==raw.size())break;i=j+1;
    }
    std::string out="/";for(std::size_t n=0;n<parts.size();++n){if(n)out+='/';out+=parts[n];}return out;
}
std::optional<bool> wildcard(std::string_view pattern,std::string_view path,std::size_t& budget){
    bool exact=pattern.ends_with("$");if(exact)pattern.remove_suffix(1);
    // Bounded greedy glob with '*' and prefix semantics. No regex backtracking.
    std::size_t p=0,s=0,star=std::string_view::npos,retry=0;
    while(s<path.size()){
        if(!budget)return {};--budget;
        if(p==pattern.size()&&!exact)return true;
        if(p<pattern.size()&&pattern[p]=='*'){star=p++;retry=s;continue;}
        if(p<pattern.size()&&pattern[p]==path[s]){++p;++s;continue;}
        if(star==std::string_view::npos)return false;p=star+1;s=++retry;
    }
    while(p<pattern.size()&&pattern[p]=='*')++p;return p==pattern.size();
}
}
SeoPage inspect_html(std::string_view html){
    if(html.empty()||html.size()>2*1024*1024)throw std::invalid_argument("HTML: предел 2 МБ");
    SeoPage out;auto low=lowercase(html);std::set<std::string> unique;std::size_t i=0;
    while((i=html.find('<',i))!=std::string_view::npos){
        if(html.substr(i,4)=="<!--"){auto end=html.find("-->",i+4);if(end==std::string_view::npos)break;i=end+3;continue;}
        auto t=tag(html,i);if(!t){++i;continue;}i=t->end;if(t->closing)continue;
        out.parsed=true;
        if(t->name=="script"||t->name=="style"||t->name=="template"||t->name=="title"||t->name=="textarea"){
            auto close="</"+t->name;auto end=low.find(close,i);while(end!=std::string::npos&&end+close.size()<low.size()&&namechar(low[end+close.size()]))end=low.find(close,end+close.size());
            if(end==std::string::npos)break;if(t->name=="title"&&out.title.empty())out.title=clean(decode(html.substr(i,end-i)));
            i=end;continue;
        }
        if(t->name=="html"&&out.language.empty())out.language=clean(attr(*t,"lang"));
        if(t->name=="h1")++out.h1;else if(t->name=="h2")++out.h2;
        else if(t->name=="img"){++out.images;if(!t->attrs.contains("alt"))++out.missing_alt;}
        else if(t->name=="meta"){
            auto key=lowercase(attr(*t,"name"));auto v=clean(attr(*t,"content"));
            if(key=="description"&&out.description.empty())out.description=v;else if(key=="robots"&&!v.empty()){if(!out.robots.empty())out.robots+=",";out.robots+=v;}
            else if(key=="viewport"&&out.viewport.empty())out.viewport=v;
        }else if(t->name=="base"&&out.base_href.empty())out.base_href=attr(*t,"href");
        else if(t->name=="link"&&out.canonical.empty()&&token_has(attr(*t,"rel"),"canonical"))out.canonical=attr(*t,"href");
        else if(t->name=="a"){++out.links_seen;auto v=attr(*t,"href");if(!v.empty()&&v.size()<=2048&&out.links.size()<500&&unique.insert(v).second)out.links.push_back(std::move(v));}
    }
    return out;
}
std::string normalized_page_text(std::string_view body,bool html){
    if(body.empty()||body.size()>2*1024*1024)return {};
    if(!html)return clean(std::string(body));
    std::string text;auto low=lowercase(body);std::size_t i=0;
    while(i<body.size()){
        auto at=body.find('<',i);if(at==std::string_view::npos){text+=decode(body.substr(i),2*1024*1024);break;}
        text+=decode(body.substr(i,at-i),2*1024*1024);text+=' ';
        if(body.substr(at,4)=="<!--"){auto end=body.find("-->",at+4);if(end==std::string_view::npos)break;i=end+3;continue;}
        auto t=tag(body,at);if(!t){i=at+1;continue;}i=t->end;
        if(!t->closing&&(t->name=="script"||t->name=="style"||t->name=="template")){
            auto close="</"+t->name;auto end=low.find(close,i);
            while(end!=std::string::npos&&end+close.size()<low.size()&&namechar(low[end+close.size()]))end=low.find(close,end+close.size());
            if(end==std::string::npos)break;i=end;
        }
    }
    return clean(std::move(text));
}
std::optional<Url> same_origin_link(const Url& from,std::string_view href){
    std::string link=trim(std::string(href));if(link.empty()||link[0]=='#'||link[0]=='?'||link.size()>2048||std::any_of(link.begin(),link.end(),[](unsigned char c){return c<=32||c==127||c=='\\'||c>=128;}))return {};
    const auto fragment=link.find('#');if(fragment!=std::string::npos)link.resize(fragment);if(link.find('?')!=std::string::npos)return {};
    try{
        if(link.starts_with("//"))link=from.scheme+":"+link;
        else if(link.starts_with("/"))link=from.origin()+link;
        else if(link.find(':')!=std::string::npos){if(link.find("://")==std::string::npos)return {};}
        else{auto base=from.path.substr(0,from.path.find('?'));link=from.origin()+base.substr(0,base.find_last_of('/')+1)+link;}
        auto result=Url::parse(link);if(result.origin()!=from.origin())return {};auto path=normalize_path(result.path);if(!path)return {};result.path=*path;return result;
    }catch(...){return {};}
}
std::vector<Fact> seo_facts(const SeoPage& p,const Url& url){
    std::vector<Fact> f;auto add=[&](std::string stage,bool ok,std::string detail){f.push_back({"SEO · "+std::move(stage),ok?"pass":"warning",std::move(detail),0});};
    if(!p.parsed){f.push_back({"SEO","unavailable","HTML не разобран; отсутствие тегов не подтверждено",0});return f;}
    auto len=chars(p.title);add("Title",len>=20&&len<=70,p.title.empty()?"Нет тега title":"Символов: "+std::to_string(len)+" (ориентир 20–70)");
    len=chars(p.description);add("description",len>=70&&len<=190,p.description.empty()?"Нет meta description":"Символов: "+std::to_string(len)+" (ориентир 70–190)");
    add("H1",p.h1==1,"H1: "+std::to_string(p.h1)+" · H2: "+std::to_string(p.h2));
    auto canonical=same_origin_link(url,p.canonical);add("canonical",canonical.has_value(),p.canonical.empty()?"Не указан":canonical?"В пределах сайта":"Внешний, непроверенный или нестандартный URL");
    add("robots meta",!token_has(p.robots,"noindex")&&!token_has(p.robots,"none"),p.robots.empty()?"Не указан":token_has(p.robots,"noindex")||token_has(p.robots,"none")?"Заявлен запрет индексации":"Запрет noindex не найден");
    add("lang",!p.language.empty(),p.language.empty()?"Атрибут lang отсутствует":"Атрибут lang присутствует");
    add("viewport",!p.viewport.empty(),p.viewport.empty()?"Нет meta viewport":"Meta viewport присутствует");
    add("alt",p.missing_alt==0,"Изображений: "+std::to_string(p.images)+" · без атрибута alt: "+std::to_string(p.missing_alt));
    f.push_back({"SEO · ссылки","observed","Найдено тегов a: "+std::to_string(p.links_seen)+" · JS не выполнялся; содержимое и URL с параметрами не сохраняются",0});
    return f;
}
RobotsPolicy parse_robots(std::string_view body){
    if(body.size()>256*1024)throw std::invalid_argument("robots.txt превышает предел");
    RobotsPolicy result;struct Group{std::vector<std::string> agent;std::vector<RobotsRule> rules;};std::vector<Group> groups;Group group;bool directives=false;
    if(body.starts_with("\xEF\xBB\xBF"))body.remove_prefix(3);
    while(!body.empty()){
        auto end=body.find('\n');auto line=trim(std::string(body.substr(0,end)));if(end==std::string_view::npos)body={};else body.remove_prefix(end+1);
        auto comment=line.find('#');if(comment!=std::string::npos)line=trim(line.substr(0,comment));auto colon=line.find(':');if(colon==std::string::npos)continue;
        auto key=lowercase(trim(line.substr(0,colon))),value=trim(line.substr(colon+1));
        if(key=="sitemap"){if(!value.empty()&&value.size()<=2048&&result.sitemap_urls.size()<16)result.sitemap_urls.push_back(value);continue;}
        if(key=="user-agent"){if(directives){groups.push_back(std::move(group));group={};directives=false;}if(!value.empty())group.agent.push_back(lowercase(value));}
        else if((key=="allow"||key=="disallow")&&!group.agent.empty()){
            directives=true;if(value.empty())continue;
            if(value[0]!='/'||value.size()>2048||group.rules.size()>=1024)throw std::invalid_argument("robots.txt: неподдерживаемое правило");
            // Refuse ambiguous encoded/non-ASCII rules instead of crawling pages they may protect.
            if(std::any_of(value.begin(),value.end(),[](unsigned char c){return c>=128||c=='%'||c=='\\';}))throw std::invalid_argument("robots.txt: неоднозначное правило кодирования");
            group.rules.push_back({value,key=="allow"});
        }
    }
    if(!group.agent.empty())groups.push_back(std::move(group));
    bool specific=false;for(const auto& g:groups)if(std::find(g.agent.begin(),g.agent.end(),"contourscopepro")!=g.agent.end())specific=true;
    for(auto& g:groups)if(std::find(g.agent.begin(),g.agent.end(),specific?"contourscopepro":"*")!=g.agent.end()){if(result.rules.size()+g.rules.size()>1024)throw std::invalid_argument("robots.txt: слишком много правил");result.rules.insert(result.rules.end(),g.rules.begin(),g.rules.end());}
    result.allow_all=result.rules.empty();return result;
}
bool RobotsPolicy::allowed(const Url& url)const{
    if(deny_all)return false;
    // A percent-encoded path can have different interpretation at the server.
    if(url.path.find('%')!=std::string::npos)return false;
    std::size_t best=0;bool found=false,allow=true;
    std::size_t budget=128000;
    for(const auto& r:rules){auto matches=wildcard(r.pattern,url.path,budget);if(!matches)return false;if(!*matches)continue;
        auto length=std::count_if(r.pattern.begin(),r.pattern.end(),[](char c){return c!='*'&&c!='$';});auto n=static_cast<std::size_t>(length);
        if(!found||n>best||(n==best&&r.allow)){best=n;allow=r.allow;found=true;}
    }
    return !found||allow;
}
}
