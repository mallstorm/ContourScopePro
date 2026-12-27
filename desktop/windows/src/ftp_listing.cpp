#include "contour/ftp_listing.hpp"
#include "contour/ssh_safety.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <stdexcept>
namespace contour {
namespace {
std::string lowercase(std::string_view in){std::string s(in);for(char& c:s)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);return s;}
std::optional<std::uint64_t> digits(std::string_view s){if(s.empty())return {};std::uint64_t n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);if(ec!=std::errc{}||end!=s.data()+s.size())return {};return n;}
struct Candidate {std::string name;bool dir=false;std::optional<std::uint64_t> bytes;};
std::optional<Candidate> mlsd_row(std::string_view line){
    auto space=line.find(' ');if(space==std::string_view::npos||space+1>=line.size())return {};
    auto facts=line.substr(0,space);std::string type;std::optional<std::uint64_t> size;
    while(!facts.empty()){auto end=facts.find(';');if(end==std::string_view::npos)return {};auto fact=facts.substr(0,end);facts.remove_prefix(end+1);if(fact.empty())continue;
        auto equal=fact.find('=');if(equal==std::string_view::npos)return {};
        auto key=lowercase(fact.substr(0,equal));auto value=fact.substr(equal+1);
        if(key=="type")type=lowercase(value);else if(key=="size")size=digits(value);
    }
    if(type!="file"&&type!="dir")return {};return Candidate{std::string(line.substr(space+1)),type=="dir",type=="dir"?std::nullopt:size};
}
std::string_view token(std::string_view& s){while(!s.empty()&&(s.front()==' '||s.front()=='\t'))s.remove_prefix(1);auto end=s.find_first_of(" \t");auto t=s.substr(0,end);if(end==std::string_view::npos)s={};else s.remove_prefix(end);return t;}
std::optional<Candidate> list_row(std::string_view line){
    if(line.empty())return {};
    if(line.front()=='-'||line.front()=='d'){
        auto perms=token(line);if(perms.size()<10||perms.size()>11||!std::all_of(perms.begin()+1,perms.begin()+10,[](char c){return c=='-'||c=='r'||c=='w'||c=='x'||c=='s'||c=='S'||c=='t'||c=='T';}))return {};
        auto links=digits(token(line));auto user=token(line),group=token(line);auto size=digits(token(line));auto month=token(line);auto day=digits(token(line));auto timestamp=token(line);bool dir=perms.front()=='d';
        static constexpr std::string_view months="JanFebMarAprMayJunJulAugSepOctNovDec";
        if(!links||user.empty()||group.empty()||!size||month.size()!=3||months.find(month)==std::string_view::npos||!day||*day<1||*day>31||timestamp.empty())return {};
        // LIST is a fallback; skip ambiguous/malformed rows, never parse symlinks.
        while(!line.empty()&&line.front()==' ')line.remove_prefix(1);
        return Candidate{std::string(line),dir,dir?std::nullopt:size};
    }
    auto date=token(line),time=token(line),kind=token(line);
    if((date.size()!=8&&date.size()!=10)||date[2]!='-'||date[5]!='-'||time.size()<4||time.find(':')==std::string_view::npos)return {};
    auto m=digits(date.substr(0,2)),d=digits(date.substr(3,2));if(!m||!d||*m<1||*m>12||*d<1||*d>31)return {};
    auto dir=lowercase(kind)=="<dir>";auto size=digits(kind);if(!dir&&!size)return {};
    while(!line.empty()&&line.front()==' ')line.remove_prefix(1);
    return Candidate{std::string(line),dir,dir?std::nullopt:size};
}
}
std::string ftp_encoded_path(std::string_view path,bool directory){
    const auto raw=ssh_path(path);std::string out;constexpr char hex[]="0123456789ABCDEF";
    for(unsigned char c:raw){if((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c=='_'||c=='~'||c=='/')out+=static_cast<char>(c);else{out+='%';out+=hex[c>>4];out+=hex[c&15];}}
    if(directory&&out.back()!='/')out+='/';if(out.size()>8192)throw std::invalid_argument("FTP path too long");return out;
}
std::string ftp_relative_command_path(std::string_view path){auto canonical=ssh_path(path);if(canonical=="/")throw std::invalid_argument("FTP: операция над корнем запрещена");return canonical.substr(1);}
FtpListing parse_ftp_listing(std::string_view body,std::string directory,bool mlsd){
    if(body.size()>4*1024*1024)throw std::runtime_error("FTP: предел списка 4 МБ");
    FtpListing out;out.directory=ssh_path(directory);out.mlsd=mlsd;std::set<std::string> seen;
    while(!body.empty()){
        auto end=body.find('\n');auto row=body.substr(0,end);if(end==std::string_view::npos)body={};else body.remove_prefix(end+1);
        if(row.ends_with('\r'))row.remove_suffix(1);if(row.empty())continue;
        auto entry=mlsd?mlsd_row(row):list_row(row);
        if(!entry||!ssh_safe_name(entry->name)||!seen.insert(entry->name).second){
            ++out.skipped;auto space=row.find(' ');auto facts=lowercase(row.substr(0,space));bool self=mlsd&&(facts.find("type=cdir;")!=std::string::npos||facts.find("type=pdir;")!=std::string::npos)&&(row.ends_with(" .")||row.ends_with(" .."));
            if(!self)++out.ambiguous;continue;
        }
        if(out.entries.size()>=4096)throw std::runtime_error("FTP: предел 4096 объектов");
        out.entries.push_back({entry->name,ssh_child(out.directory,entry->name),entry->dir,entry->bytes});
    }
    std::sort(out.entries.begin(),out.entries.end(),[](const auto& a,const auto& b){if(a.directory!=b.directory)return a.directory;return a.name<b.name;});
    return out;
}
}
