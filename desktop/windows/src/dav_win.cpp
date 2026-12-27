#include "contour/dav_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <winhttp.h>
#include <objbase.h>
#include <objidl.h>
#include <xmllite.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <functional>
#include <random>
#include <set>
#include <stdexcept>
#include <span>
namespace contour {
namespace {
constexpr std::uint64_t file_limit=256ull*1024*1024,list_limit=4ull*1024*1024;
struct WinHandle {HANDLE h=INVALID_HANDLE_VALUE;~WinHandle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}WinHandle()=default;WinHandle(const WinHandle&)=delete;void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}};
struct Internet {HINTERNET h{};explicit Internet(HINTERNET v):h(v){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
template<class T>struct Com{T* p{};~Com(){if(p)p->Release();}Com()=default;Com(const Com&)=delete;};
template<class S>struct Zero {S& value;~Zero(){if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(typename S::value_type));}};
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());}
[[noreturn]] void fail(const char* stage){
    auto c=GetLastError();if(c==ERROR_WINHTTP_SECURE_FAILURE)throw std::runtime_error("WebDAV: TLS/сертификат не подтверждён");
    throw std::runtime_error(std::string(stage)+" · Windows "+std::to_string(c));
}
void checked(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Некорректный WebDAV XML");}
std::wstring_view local_name(IXmlReader* r){const wchar_t* s=nullptr;UINT n=0;checked(r->GetLocalName(&s,&n));return s?std::wstring_view(s,n):std::wstring_view{};}
std::wstring_view ns(IXmlReader* r){const wchar_t* s=nullptr;UINT n=0;checked(r->GetNamespaceUri(&s,&n));return {s,n};}
std::string text_value(IXmlReader* r){const wchar_t* s=nullptr;UINT n=0;checked(r->GetValue(&s,&n));if(n>4096)throw std::runtime_error("Слишком длинное поле WebDAV");return utf8(std::wstring(s,n));}
bool valid_etag(std::string_view tag){
    return tag.size()>=2&&tag.size()<=512&&tag.front()=='"'&&tag.back()=='"'&&std::none_of(tag.begin()+1,tag.end()-1,[](unsigned char c){return c<=32||c>=127||c=='"';});
}
bool status_success(std::string_view value){
    auto pos=value.find(' ');if(!value.starts_with("HTTP/")||pos==std::string_view::npos||value.size()-pos<4)return false;
    auto number=value.substr(pos+1,3);return number[0]=='2'&&number[1]>='0'&&number[1]<='9'&&number[2]>='0'&&number[2]<='9'&&(value.size()==pos+4||value[pos+4]==' ');
}
struct Transfer {int status=0;std::uint64_t bytes=0;std::string body;};
struct Request {
    std::wstring method;
    std::string path;
    std::wstring headers;
    std::string body;
    HANDLE input=INVALID_HANDLE_VALUE;
    std::uint64_t input_size=0;
    std::function<void(std::span<const char>)> output;
    std::uint64_t max_output=list_limit;
    std::vector<int> accepted;
    bool read_body=true;
};
void check_status(int status,std::span<const int> permitted){
    if(std::find(permitted.begin(),permitted.end(),status)!=permitted.end())return;
    if(status==401||status==403)throw std::runtime_error("WebDAV: HTTP "+std::to_string(status)+", проверьте пароль или права");
    if(status==412)throw std::runtime_error("WebDAV: условие безопасности не выполнено (объект существует или изменился)");
    if(status>=300&&status<400)throw std::runtime_error("WebDAV: перенаправление не выполнено; укажите конечный URL");
    throw std::runtime_error("WebDAV HTTP "+std::to_string(status));
}
std::optional<std::uint64_t> content_length(HINTERNET request){
    wchar_t b[40]{};DWORD count=sizeof(b);if(!WinHttpQueryHeaders(request,WINHTTP_QUERY_CONTENT_LENGTH,WINHTTP_HEADER_NAME_BY_INDEX,b,&count,WINHTTP_NO_HEADER_INDEX))return {};
    auto s=utf8(b);std::uint64_t n=0;auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),n);if(ec!=std::errc{}||end!=s.data()+s.size())throw std::runtime_error("Некорректный Content-Length");return n;
}
Transfer transfer(const Url& root,const std::string& user,const std::string& password,Request& opts,std::stop_token stop){
    const auto begun=std::chrono::steady_clock::now();auto check=[&]{if(stop.stop_requested())throw std::runtime_error("Отменено");if(std::chrono::steady_clock::now()-begun>std::chrono::minutes(3))throw std::runtime_error("WebDAV: время операции истекло");};check();
    Internet session(WinHttpOpen(L"ContourScopePro WebDAV",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session.h||!WinHttpSetTimeouts(session.h,4000,4000,5000,5000))fail("WinHTTP");
    Internet connect(WinHttpConnect(session.h,wide(root.host).c_str(),root.port,0));if(!connect.h)fail("WebDAV подключение");
    auto wide_path=wide(opts.path);Internet req(WinHttpOpenRequest(connect.h,opts.method.c_str(),wide_path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,root.secure()?WINHTTP_FLAG_SECURE:0));
    if(!req.h)fail("WebDAV запрос");
    DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))fail("WebDAV политика редиректов");
    auto headers=opts.headers+L"Accept-Encoding: identity\r\n";Zero wipe_headers{headers};
    if(!user.empty()||!password.empty()){
        auto token=dav_basic_token(user,password);Zero wipe_token{token};
        auto token_wide=wide(token);Zero wipe_wide{token_wide};headers+=L"Authorization: Basic ";headers+=token_wide;headers+=L"\r\n";
    }
    auto total=opts.input!=INVALID_HANDLE_VALUE?opts.input_size:opts.body.size();
    if(total>file_limit)throw std::runtime_error("Лимит WebDAV 256 МБ");
    auto body_ptr=opts.input!=INVALID_HANDLE_VALUE||opts.body.empty()?WINHTTP_NO_REQUEST_DATA:static_cast<LPVOID>(opts.body.data());
    DWORD initial=opts.input!=INVALID_HANDLE_VALUE?0:static_cast<DWORD>(opts.body.size());
    if(!WinHttpSendRequest(req.h,headers.c_str(),static_cast<DWORD>(headers.size()),body_ptr,initial,static_cast<DWORD>(total),0))fail("WebDAV отправка");
    if(!headers.empty())SecureZeroMemory(headers.data(),headers.size()*sizeof(wchar_t));
    std::array<char,65536> buffer{};std::uint64_t sent=0;
    while(opts.input!=INVALID_HANDLE_VALUE&&sent<opts.input_size){
        check();DWORD read=0,want=static_cast<DWORD>(std::min<std::uint64_t>(buffer.size(),opts.input_size-sent));
        if(!ReadFile(opts.input,buffer.data(),want,&read,nullptr)||!read)throw std::runtime_error("Не удалось прочитать выбранный файл");
        DWORD written=0;if(!WinHttpWriteData(req.h,buffer.data(),read,&written)||written!=read)fail("WebDAV отправка файла");sent+=written;
    }
    check();if(!WinHttpReceiveResponse(req.h,nullptr))fail("WebDAV ответ");
    DWORD status=0,n=sizeof(status);if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&n,WINHTTP_NO_HEADER_INDEX))fail("WebDAV HTTP статус");
    check_status(static_cast<int>(status),opts.accepted);
    Transfer out;out.status=static_cast<int>(status);
    if(!opts.read_body)return out;
    auto declared=content_length(req.h);if(declared&&*declared>opts.max_output)throw std::runtime_error("WebDAV: превышен лимит ответа");
    for(;;){
        check();DWORD got=0;if(!WinHttpReadData(req.h,buffer.data(),static_cast<DWORD>(buffer.size()),&got))fail("WebDAV чтение");
        if(!got)break;if(got>opts.max_output-out.bytes)throw std::runtime_error("WebDAV: превышен лимит ответа");
        if(opts.output)opts.output({buffer.data(),got});else out.body.append(buffer.data(),got);out.bytes+=got;
    }
    if(declared&&*declared!=out.bytes)throw std::runtime_error("WebDAV: неполный ответ");
    return out;
}
void ensure_child(const std::string& root,const std::string& path){if(!dav_under_root(root,path)||dav_path(path,true)==root)throw std::invalid_argument("Операция только внутри выбранной папки WebDAV, не над корнем");}
void if_match(Request& req,const std::string& etag){if(valid_etag(etag))req.headers+=L"If-Match: "+wide(etag)+L"\r\n";}
void ensure_absent(const Url& origin,const std::string& user,const std::string& password,const std::string& path,std::stop_token stop){
    Request head;head.method=L"HEAD";head.path=path;head.accepted={200,204,404};head.read_body=false;
    auto result=transfer(origin,user,password,head,stop);if(result.status!=404)throw std::runtime_error("WebDAV: объект уже существует, перезапись запрещена");
}
class TempFile {
    std::filesystem::path tmp_,target_;WinHandle file_;
public:
    explicit TempFile(std::filesystem::path target):target_(std::move(target)){
        if(target_.empty()||std::filesystem::exists(target_))throw std::runtime_error("Выберите новый локальный файл (без перезаписи)");
        std::random_device rnd;
        for(int i=0;i<8;++i){tmp_=target_;tmp_+=L".dav-part-"+std::to_wstring(rnd());file_.h=CreateFileW(tmp_.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file_.h!=INVALID_HANDLE_VALUE)return;if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)break;}
        tmp_.clear();throw std::runtime_error("Не удалось создать временный файл");
    }
    ~TempFile(){file_.close();if(!tmp_.empty())DeleteFileW(tmp_.c_str());}
    void write(std::span<const char> data){DWORD out=0;if(!WriteFile(file_.h,data.data(),static_cast<DWORD>(data.size()),&out,nullptr)||out!=data.size())throw std::runtime_error("Не удалось записать локальный файл");}
    void finish(){if(!FlushFileBuffers(file_.h))throw std::runtime_error("Не удалось записать данные на диск");file_.close();if(!MoveFileExW(tmp_.c_str(),target_.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Файл не опубликован: путь занят или недоступен");tmp_.clear();}
};
}
std::vector<DavEntry> parse_dav_multistatus(const std::string& xml,const Url& origin,std::string directory){
    if(xml.empty()||xml.size()>list_limit)throw std::invalid_argument("WebDAV: предел 4 МБ XML");
    directory=dav_path(directory,true);
    Com<IStream> stream;checked(CreateStreamOnHGlobal(nullptr,TRUE,&stream.p));ULONG written=0;checked(stream.p->Write(xml.data(),static_cast<ULONG>(xml.size()),&written));if(written!=xml.size())throw std::runtime_error("Неполный XML");LARGE_INTEGER zero{};checked(stream.p->Seek(zero,STREAM_SEEK_SET,nullptr));
    Com<IXmlReader> rd;checked(CreateXmlReader(__uuidof(IXmlReader),reinterpret_cast<void**>(&rd.p),nullptr));checked(rd.p->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Prohibit));checked(rd.p->SetProperty(XmlReaderProperty_MaxElementDepth,16));checked(rd.p->SetInput(stream.p));
    struct Prop{bool type=false,collection=false;std::string status,length,etag;};
    Prop prop,valid;std::string href;bool root=false,active=false,have_prop=false,self_confirmed=false;std::vector<std::wstring> stack;std::set<std::string> seen;std::vector<DavEntry> result;
    auto end=[&]{
        if(stack.size()==3&&stack[0]==L"multistatus"&&stack[1]==L"response"&&stack[2]==L"propstat"){
            if(status_success(prop.status)){if(prop.type){valid.type=true;valid.collection=prop.collection;}if(!prop.length.empty())valid.length=prop.length;if(!prop.etag.empty())valid.etag=prop.etag;have_prop=true;}
        }
        if(stack.size()==2&&stack[0]==L"multistatus"&&stack[1]==L"response"){
            if(active&&have_prop&&valid.type&&!href.empty()){
                std::string path;try{auto h=trim(href);if(h.starts_with("/")){if(!h.starts_with("//"))path=h;}
                    else{auto url=Url::parse(h);if(url.origin()==origin.origin())path=url.path;}}catch(...){}
                if(valid.collection){try{if(dav_path(path,true)==directory)self_confirmed=true;}catch(...){}}
                if(auto child=dav_immediate_child(directory,path,valid.collection)){
                    if(result.size()>=4096)throw std::runtime_error("WebDAV: не более 4096 записей каталога");
                    DavEntry e;e.path=*child;e.name=dav_display_name(*child);e.directory=valid.collection;
                    auto size=trim(valid.length);std::uint64_t count=0;auto [p,ec]=std::from_chars(size.data(),size.data()+size.size(),count);if(!size.empty()&&ec==std::errc{}&&p==size.data()+size.size()&&!e.directory)e.bytes=count;
                    auto etag=trim(valid.etag);if(valid_etag(etag))e.etag=etag;
                    if(seen.insert(e.path).second)result.push_back(std::move(e));
                }
            }
            active=false;
        }
        if(!stack.empty())stack.pop_back();
    };
    auto match=[&](std::initializer_list<std::wstring_view> path){return stack.size()==path.size()&&std::equal(path.begin(),path.end(),stack.begin());};
    auto append=[](std::string& dst,std::string text){if(dst.size()+text.size()>4096)throw std::runtime_error("Слишком длинное поле WebDAV");dst+=text;};
    XmlNodeType type{};HRESULT hr;
    while((hr=rd.p->Read(&type))==S_OK){
        if(type==XmlNodeType_Element){
            bool dav=ns(rd.p)==L"DAV:";stack.push_back(dav?std::wstring(local_name(rd.p)):L"");
            if(stack.size()==1){if(root||stack[0]!=L"multistatus")throw std::runtime_error("Ожидался DAV:multistatus");root=true;}
            if(match({L"multistatus",L"response"})){active=true;have_prop=false;href.clear();prop={};valid={};}
            else if(match({L"multistatus",L"response",L"propstat"}))prop={};
            else if(match({L"multistatus",L"response",L"propstat",L"prop",L"resourcetype"}))prop.type=true;
            else if(match({L"multistatus",L"response",L"propstat",L"prop",L"resourcetype",L"collection"}))prop.collection=true;
            if(rd.p->IsEmptyElement())end();
        }else if(type==XmlNodeType_EndElement){if(stack.empty())throw std::runtime_error("WebDAV XML: неверный конец");end();}
        else if(type==XmlNodeType_Text||type==XmlNodeType_CDATA||type==XmlNodeType_Whitespace){
            if(match({L"multistatus",L"response",L"href"}))append(href,text_value(rd.p));
            else if(match({L"multistatus",L"response",L"propstat",L"status"}))append(prop.status,text_value(rd.p));
            else if(match({L"multistatus",L"response",L"propstat",L"prop",L"getcontentlength"}))append(prop.length,text_value(rd.p));
            else if(match({L"multistatus",L"response",L"propstat",L"prop",L"getetag"}))append(prop.etag,text_value(rd.p));
        }
    }
    checked(hr);if(!root||!stack.empty())throw std::runtime_error("WebDAV XML не завершён");
    if(result.empty()&&!self_confirmed)throw std::runtime_error("Ответ не подтверждает запрошенный каталог");
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){if(a.directory!=b.directory)return a.directory;return a.name<b.name;});return result;
}
DavClient::DavClient(std::string input,std::string user,std::string password):user_(std::move(user)),password_(std::move(password)){
    try{origin_=Url::parse(input);root_=dav_path(origin_.path,true);origin_.path="/";auto token=dav_basic_token(user_,password_);wipe(token);}catch(...){wipe(user_);wipe(password_);throw;}
}
DavClient::~DavClient(){wipe(user_);wipe(password_);}
DavReply DavClient::list(std::string path,std::stop_token stop)const{
    path=dav_path(path,true);if(!dav_under_root(root_,path))throw std::invalid_argument("Папка вне корня WebDAV");
    Request rq;rq.method=L"PROPFIND";rq.path=path;rq.headers=L"Depth: 1\r\nContent-Type: application/xml; charset=utf-8\r\n";
    rq.body="<?xml version=\"1.0\" encoding=\"utf-8\"?><D:propfind xmlns:D=\"DAV:\"><D:prop><D:resourcetype/><D:getcontentlength/><D:getetag/></D:prop></D:propfind>";rq.accepted={207};
    auto res=transfer(origin_,user_,password_,rq,stop);return {res.status,res.bytes,"Каталог получен",parse_dav_multistatus(res.body,origin_,path)};
}
DavReply DavClient::download(const DavEntry& entry,const std::filesystem::path& dest,std::stop_token stop)const{
    if(entry.directory)throw std::invalid_argument("Выберите файл");auto path=dav_path(entry.path,false);ensure_child(root_,path);
    if(entry.bytes&&*entry.bytes>file_limit)throw std::runtime_error("Лимит скачивания 256 МБ");
    TempFile file(dest);Request rq;rq.method=L"GET";rq.path=path;rq.accepted={200};rq.max_output=file_limit;rq.output=[&](auto bytes){file.write(bytes);};if_match(rq,entry.etag);
    auto res=transfer(origin_,user_,password_,rq,stop);if(stop.stop_requested())throw std::runtime_error("Отменено");
    if(entry.bytes&&*entry.bytes!=res.bytes)throw std::runtime_error("Размер файла изменился; скачивание не опубликовано");file.finish();return {res.status,res.bytes,"Файл сохранён",{}};
}
DavReply DavClient::upload(std::string directory,const std::filesystem::path& local,std::stop_token stop)const{
    auto root=dav_path(directory,true);if(!dav_under_root(root_,root))throw std::invalid_argument("Папка вне корня WebDAV");
    auto name=utf8(local.filename().wstring());auto path=dav_child(root,name,false);ensure_child(root_,path);
    WinHandle file;file.h=CreateFileW(local.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);if(file.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось открыть выбранный файл");
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};if(GetFileType(file.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(file.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!GetFileSizeEx(file.h,&size)||size.QuadPart<0||std::uint64_t(size.QuadPart)>file_limit)throw std::runtime_error("Только обычный файл до 256 МБ");
    ensure_absent(origin_,user_,password_,path,stop);Request rq;rq.method=L"PUT";rq.path=path;rq.headers=L"If-None-Match: *\r\nContent-Type: application/octet-stream\r\n";rq.input=file.h;rq.input_size=size.QuadPart;rq.accepted={201};rq.read_body=false;
    auto res=transfer(origin_,user_,password_,rq,stop);return {res.status,rq.input_size,"Новый файл создан",{}};
}
DavReply DavClient::mkdir(std::string directory,std::string name,std::stop_token stop)const{
    auto base=dav_path(directory,true);if(!dav_under_root(root_,base))throw std::invalid_argument("Папка вне корня WebDAV");auto path=dav_child(base,name,true);
    ensure_child(root_,path);ensure_absent(origin_,user_,password_,path,stop);Request rq;rq.method=L"MKCOL";rq.path=path;rq.headers=L"If-None-Match: *\r\n";rq.accepted={201};rq.read_body=false;
    auto res=transfer(origin_,user_,password_,rq,stop);return {res.status,0,"Папка создана",{}};
}
DavReply DavClient::rename(const DavEntry& entry,std::string name,std::stop_token stop)const{
    auto path=dav_path(entry.path,entry.directory);ensure_child(root_,path);
    auto raw=path;if(raw.back()=='/')raw.pop_back();auto base=raw.substr(0,raw.find_last_of('/')+1);auto dest=dav_child(base,name,entry.directory);
    if(dest==path)throw std::invalid_argument("Имя не изменилось");ensure_child(root_,dest);ensure_absent(origin_,user_,password_,dest,stop);
    Request rq;rq.method=L"MOVE";rq.path=path;rq.headers=L"Destination: "+wide(origin_.origin()+dest)+L"\r\nOverwrite: F\r\n";if_match(rq,entry.etag);rq.accepted={201};rq.read_body=false;auto res=transfer(origin_,user_,password_,rq,stop);
    return {res.status,0,"Объект переименован",{}};
}
DavReply DavClient::remove(const DavEntry& entry,std::stop_token stop)const{
    auto path=dav_path(entry.path,entry.directory);ensure_child(root_,path);Request rq;rq.method=L"DELETE";rq.path=path;rq.accepted={200,204};rq.read_body=false;if_match(rq,entry.etag);
    auto res=transfer(origin_,user_,password_,rq,stop);return {res.status,0,"Объект удалён",{}};
}
}
