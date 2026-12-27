#include <windows.h>
#include <curl/curl.h>
#include "contour/ftp_win.hpp"
#include "contour/ssh_safety.hpp"
#include "contour/lan_plan.hpp"
#include "contour/domain.hpp"
#include "contour/platform.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <random>
#include <stdexcept>
namespace contour {
namespace {
constexpr std::uint64_t file_limit=256ull*1024*1024;
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());}
struct Runtime {Runtime(){if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("FTP: libcurl не инициализирован");}~Runtime(){curl_global_cleanup();}};
void global(){static Runtime runtime;}
struct Easy{CURL* p=nullptr;Easy(){global();p=curl_easy_init();if(!p)throw std::runtime_error("FTP: не удалось создать соединение");}~Easy(){curl_easy_cleanup(p);}Easy(const Easy&)=delete;};
struct Commands {curl_slist* p=nullptr;~Commands(){curl_slist_free_all(p);}void add(const std::string& s){auto next=curl_slist_append(p,s.c_str());if(!next)throw std::bad_alloc();p=next;}};
struct File{HANDLE h=INVALID_HANDLE_VALUE;~File(){close();}void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}};
class Download{
    std::filesystem::path path_,part_;File file_;
public:
    explicit Download(std::filesystem::path path):path_(std::move(path)){
        if(path_.empty()||std::filesystem::exists(path_))throw std::runtime_error("FTP: выберите новый локальный файл");
        std::random_device random;
        for(unsigned i=0;i<8;++i){part_=path_;part_+=L".ftp-part-"+std::to_wstring(random());file_.h=CreateFileW(part_.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file_.h!=INVALID_HANDLE_VALUE)return;if(GetLastError()!=ERROR_ALREADY_EXISTS&&GetLastError()!=ERROR_FILE_EXISTS)break;}
        part_.clear();throw std::runtime_error("FTP: не удалось создать временный файл");
    }
    ~Download(){file_.close();if(!part_.empty())DeleteFileW(part_.c_str());}
    bool write(const char* data,std::size_t n){DWORD wrote=0;return n<=0xffffffffull&&WriteFile(file_.h,data,static_cast<DWORD>(n),&wrote,nullptr)&&wrote==n;}
    void finish(){if(!FlushFileBuffers(file_.h))throw std::runtime_error("FTP: запись на диск не подтверждена");file_.close();if(!MoveFileExW(part_.c_str(),path_.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("FTP: путь занят, перезапись запрещена");part_.clear();}
};
std::uint64_t local_file(File& f,const std::filesystem::path& path){
    f.h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(f.h==INVALID_HANDLE_VALUE)throw std::runtime_error("FTP: не удалось открыть выбранный файл");
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER n{};
    if(GetFileType(f.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(f.h,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!GetFileSizeEx(f.h,&n)||n.QuadPart<0||std::uint64_t(n.QuadPart)>file_limit)throw std::runtime_error("FTP: нужен обычный файл до 256 МБ");return static_cast<std::uint64_t>(n.QuadPart);
}
struct Sink{std::uint64_t count=0,limit=0;std::string text;Download* file=nullptr;bool failed=false;};
size_t write(char* data,size_t size,size_t nmemb,void* userdata){
    auto& out=*static_cast<Sink*>(userdata);
    try{if(size&&nmemb>SIZE_MAX/size){out.failed=true;return 0;}auto n=size*nmemb;if(n>out.limit-out.count){out.failed=true;return 0;}
        if(out.file){if(!out.file->write(data,n)){out.failed=true;return 0;}}else out.text.append(data,n);out.count+=n;return n;
    }catch(...){out.failed=true;return 0;}
}
struct Source{HANDLE handle=INVALID_HANDLE_VALUE;std::uint64_t total=0,position=0;bool failed=false;};
size_t read(char* data,size_t size,size_t nmemb,void* userdata){
    auto& in=*static_cast<Source*>(userdata);
    if(size&&nmemb>SIZE_MAX/size){in.failed=true;return CURL_READFUNC_ABORT;}auto request=std::min<std::uint64_t>(size*nmemb,in.total-in.position);
    if(!request)return 0;DWORD got=0;auto want=static_cast<DWORD>(std::min<std::uint64_t>(request,65536));
    if(!ReadFile(in.handle,data,want,&got,nullptr)||!got){in.failed=true;return CURL_READFUNC_ABORT;}
    in.position+=got;return got;
}
int progress(void* arg,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<std::stop_token*>(arg)->stop_requested()?1:0;}
struct Result{CURLcode code=CURLE_OK;long status=0;std::uint64_t bytes=0;};
template<typename T>void option(CURL* p,CURLoption name,T value){if(curl_easy_setopt(p,name,value)!=CURLE_OK)throw std::runtime_error("FTP: не удалось применить политику клиента");}
struct Request{std::string url;const char* custom=nullptr;Commands* commands=nullptr;Source* upload=nullptr;Sink* sink=nullptr;bool no_body=false;};
Result perform(const std::string& origin,FtpSecurity security,const std::string& user,const std::string& password,Request request,std::stop_token stop){
    if(stop.stop_requested())throw std::runtime_error("Отменено");
    Easy easy;auto p=easy.p;auto url=origin+request.url;Sink discard{0,4096};
    if(!request.sink)request.sink=&discard;
    option(p,CURLOPT_URL,url.c_str());option(p,CURLOPT_PROTOCOLS_STR,"ftp,ftps");
    option(p,CURLOPT_PROXY,"");option(p,CURLOPT_NOPROXY,"*");option(p,CURLOPT_FOLLOWLOCATION,0L);
    option(p,CURLOPT_USERNAME,user.c_str());option(p,CURLOPT_PASSWORD,password.c_str());
    option(p,CURLOPT_CONNECTTIMEOUT_MS,6000L);option(p,CURLOPT_TIMEOUT_MS,180000L);option(p,CURLOPT_LOW_SPEED_LIMIT,1L);option(p,CURLOPT_LOW_SPEED_TIME,12L);
    option(p,CURLOPT_NOSIGNAL,1L);option(p,CURLOPT_VERBOSE,0L);option(p,CURLOPT_FRESH_CONNECT,1L);option(p,CURLOPT_FORBID_REUSE,1L);
    option(p,CURLOPT_FTP_USE_EPSV,1L);option(p,CURLOPT_FTP_SKIP_PASV_IP,1L);option(p,CURLOPT_FTP_FILEMETHOD,static_cast<long>(CURLFTPMETHOD_MULTICWD));
    if(security==FtpSecurity::plain)option(p,CURLOPT_USE_SSL,static_cast<long>(CURLUSESSL_NONE));
    else{
        option(p,CURLOPT_USE_SSL,static_cast<long>(CURLUSESSL_ALL));option(p,CURLOPT_FTPSSLAUTH,static_cast<long>(CURLFTPAUTH_TLS));
        option(p,CURLOPT_FTP_SSL_CCC,static_cast<long>(CURLFTPSSL_CCC_NONE));option(p,CURLOPT_SSL_VERIFYPEER,1L);option(p,CURLOPT_SSL_VERIFYHOST,2L);option(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    }
    option(p,CURLOPT_XFERINFOFUNCTION,progress);option(p,CURLOPT_XFERINFODATA,&stop);option(p,CURLOPT_NOPROGRESS,0L);
    option(p,CURLOPT_WRITEFUNCTION,write);option(p,CURLOPT_WRITEDATA,request.sink);
    if(request.custom)option(p,CURLOPT_CUSTOMREQUEST,request.custom);
    if(request.commands)option(p,CURLOPT_QUOTE,request.commands->p);
    if(request.no_body)option(p,CURLOPT_NOBODY,1L);
    if(request.upload){option(p,CURLOPT_UPLOAD,1L);option(p,CURLOPT_INFILESIZE_LARGE,static_cast<curl_off_t>(request.upload->total));option(p,CURLOPT_READFUNCTION,read);option(p,CURLOPT_READDATA,request.upload);}
    else if(request.sink->file)option(p,CURLOPT_MAXFILESIZE_LARGE,static_cast<curl_off_t>(request.sink->limit));
    Result result;result.code=curl_easy_perform(p);curl_easy_getinfo(p,CURLINFO_RESPONSE_CODE,&result.status);
    result.bytes=request.upload?request.upload->position:request.sink->count;
    if(stop.stop_requested())throw std::runtime_error("Отменено");
    if(request.sink->failed||(request.upload&&request.upload->failed))throw std::runtime_error("FTP: файл/ответ превышает предел или ошибка чтения/записи");
    if(result.code==CURLE_OK&&request.upload&&request.upload->position!=request.upload->total)throw std::runtime_error("FTP: передан неполный локальный файл");
    return result;
}
void accepted(const Result& r){
    if(r.code==CURLE_OK&&r.status>=200&&r.status<300)return;
    if(r.code==CURLE_PEER_FAILED_VERIFICATION||r.code==CURLE_SSL_CONNECT_ERROR||r.code==CURLE_SSL_CACERT_BADFILE)throw std::runtime_error("FTPS: TLS/сертификат не подтверждён");
    throw std::runtime_error("FTP: сервер не подтвердил операцию; код "+std::to_string(r.status)+" / curl "+std::to_string(static_cast<int>(r.code)));
}
bool equal_name(const std::string& a,const std::string& b){
    auto x=wide(a),y=wide(b);return CompareStringOrdinal(x.data(),static_cast<int>(x.size()),y.data(),static_cast<int>(y.size()),TRUE)==CSTR_EQUAL;
}
}
FtpClient::FtpClient(FtpSecurity security,std::string host,unsigned short port,std::string user,std::string password,std::string root):security_(security),user_(std::move(user)),password_(std::move(password)){
    try{
        if(!port||host.empty()||host.find_first_of("/?#@ ")!=std::string::npos)throw std::invalid_argument("FTP: укажите сервер и порт");
        auto url=Url::parse("https://"+host+":"+std::to_string(port)+"/");
        auto dns_host=url.host;while(!dns_host.empty()&&dns_host.back()=='.')dns_host.pop_back();if(dns_host=="onion"||dns_host=="i2p"||dns_host.ends_with(".onion")||dns_host.ends_with(".i2p"))throw std::invalid_argument("FTP: адрес скрытой сети нельзя отправлять в системный DNS");
        if(security==FtpSecurity::plain){auto ip=Subnet4::ip(url.host);if(Subnet4::text(ip)!=url.host||((ip>>24)!=127&&!private_lan_ipv4(ip)))throw std::invalid_argument("Обычный FTP без TLS только для явно выбранной частной IPv4 сети");}
        if(user_.empty())user_="anonymous";if(user_.size()>256||password_.size()>4096||std::any_of(user_.begin(),user_.end(),[](unsigned char c){return c<32||c==127;})||std::any_of(password_.begin(),password_.end(),[](unsigned char c){return c<32||c==127;}))throw std::invalid_argument("FTP: неверный логин/пароль");
        auto h=url.host.find(':')==std::string::npos?url.host:"["+url.host+"]";
        origin_=std::string(security==FtpSecurity::implicit_tls?"ftps://":"ftp://")+h+":"+std::to_string(port);root_=ssh_path(root);
    }catch(...){wipe(user_);wipe(password_);throw;}
}
FtpClient::~FtpClient(){wipe(user_);wipe(password_);}
FtpListing FtpClient::list(std::string directory,std::stop_token stop)const{
    directory=ssh_path(directory);if(!ssh_under_root(root_,directory))throw std::invalid_argument("FTP: путь вне выбранной папки");
    Sink listing{0,4*1024*1024};Request request;request.url=ftp_encoded_path(directory,true);request.custom="MLSD";request.sink=&listing;
    auto r=perform(origin_,security_,user_,password_,request,stop);
    if(r.code==CURLE_OK&&r.status>=200&&r.status<300)return parse_ftp_listing(listing.text,directory,true);
    if(r.status!=500&&r.status!=501&&r.status!=502&&r.status!=504){accepted(r);throw std::runtime_error("FTP: список не получен");}
    listing={0,4*1024*1024};request.custom=nullptr;r=perform(origin_,security_,user_,password_,request,stop);accepted(r);
    return parse_ftp_listing(listing.text,directory,false);
}
FtpListing FtpClient::require_mlsd(const std::string& directory,std::stop_token stop)const{
    auto rows=list(directory,stop);if(!rows.mlsd)throw std::runtime_error("FTP: сервер вернул только LIST; безопасные операции с файлами требуют однозначного MLSD");return rows;
}
FtpEntry FtpClient::require_entry(const FtpEntry& entry,std::stop_token stop)const{
    auto path=ssh_path(entry.path);if(!ssh_under_root(root_,path)||path==root_)throw std::invalid_argument("FTP: операция только внутри выбранного корня");
    auto listing=require_mlsd(ssh_parent(root_,path),stop);
    for(const auto& value:listing.entries)if(value.path==path&&value.directory==entry.directory)return value;
    throw std::runtime_error("FTP: объект изменился или его тип не подтверждён");
}
void FtpClient::require_absent(const std::string& directory,const std::string& name,std::stop_token stop)const{
    auto rows=require_mlsd(directory,stop);
    for(const auto& entry:rows.entries)if(equal_name(entry.name,name))throw std::runtime_error("FTP: одноимённый объект уже существует");
    if(rows.ambiguous)throw std::runtime_error("FTP: неполный MLSD, отсутствие объекта не гарантируется");
}
std::uint64_t FtpClient::download(const FtpEntry& entry,const std::filesystem::path& target,std::stop_token stop)const{
    auto checked=require_entry(entry,stop);if(checked.directory||!checked.bytes||*checked.bytes>file_limit||(entry.bytes&&*entry.bytes!=*checked.bytes))throw std::runtime_error("FTP: размер файла неизвестен, изменился или превышает 256 МБ");
    Download out(target);Sink sink{0,file_limit,{},&out};Request request;request.url=ftp_encoded_path(checked.path,false);request.sink=&sink;
    auto r=perform(origin_,security_,user_,password_,request,stop);accepted(r);if(r.bytes!=*checked.bytes)throw std::runtime_error("FTP: неполный файл");out.finish();return r.bytes;
}
std::uint64_t FtpClient::upload(std::string directory,const std::filesystem::path& path,std::stop_token stop)const{
    auto base=ssh_path(directory);if(!ssh_under_root(root_,base))throw std::invalid_argument("FTP: путь вне корня");auto name=utf8(path.filename().wstring());auto dest=ssh_child(base,name);require_absent(base,name,stop);
    File file;auto n=local_file(file,path);std::random_device random;auto temp_name=".contour-ftp-"+std::to_string(random())+"-"+std::to_string(random());auto temp=ssh_child(base,temp_name);require_absent(base,temp_name,stop);
    Source source{file.h,n};Request upload;upload.url=ftp_encoded_path(temp,false);upload.upload=&source;
    try{
        auto r=perform(origin_,security_,user_,password_,upload,stop);accepted(r);
        require_absent(base,name,stop);Commands commands;commands.add("RNFR "+ftp_relative_command_path(temp));commands.add("RNTO "+ftp_relative_command_path(dest));
        Request publish;publish.url="/";publish.commands=&commands;publish.no_body=true;accepted(perform(origin_,security_,user_,password_,publish,stop));
        auto rows=require_mlsd(base,stop);for(const auto& f:rows.entries)if(f.path==dest&&!f.directory&&f.bytes&&*f.bytes==n)return n;
        throw std::runtime_error("FTP: размер нового файла не подтверждён");
    }catch(...){throw std::runtime_error("FTP: публикация не подтверждена, возможен временный объект "+temp_name);}
}
void FtpClient::mkdir(std::string directory,std::string name,std::stop_token stop)const{
    auto base=ssh_path(directory);if(!ssh_under_root(root_,base))throw std::invalid_argument("FTP: путь вне корня");auto dest=ssh_child(base,name);require_absent(base,name,stop);
    Commands commands;commands.add("MKD "+ftp_relative_command_path(dest));Request request;request.url="/";request.commands=&commands;request.no_body=true;accepted(perform(origin_,security_,user_,password_,request,stop));
}
void FtpClient::rename(const FtpEntry& entry,std::string name,std::stop_token stop)const{
    auto checked=require_entry(entry,stop);auto base=ssh_parent(root_,checked.path);auto dest=ssh_child(base,name);require_absent(base,name,stop);
    Commands commands;commands.add("RNFR "+ftp_relative_command_path(checked.path));commands.add("RNTO "+ftp_relative_command_path(dest));Request request;request.url="/";request.commands=&commands;request.no_body=true;accepted(perform(origin_,security_,user_,password_,request,stop));
}
void FtpClient::remove(const FtpEntry& entry,std::stop_token stop)const{
    auto checked=require_entry(entry,stop);Commands commands;commands.add(std::string(checked.directory?"RMD ":"DELE ")+ftp_relative_command_path(checked.path));Request request;request.url="/";request.commands=&commands;request.no_body=true;accepted(perform(origin_,security_,user_,password_,request,stop));
}
}
