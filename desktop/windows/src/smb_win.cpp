#include "contour/smb_win.hpp"
#include <winsock2.h>
#include <windows.h>
#include <fcntl.h>
#include <ctime>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <algorithm>
#include <iterator>
#include <array>
#include <random>
#include <chrono>
#include <filesystem>
#include <stdexcept>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
void erase(std::string& value)noexcept{if(!value.empty())SecureZeroMemory(value.data(),value.size());value.clear();}
struct Winsock{Winsock(){WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("SMB: Winsock недоступен");}~Winsock(){WSACleanup();}};
class Module{
    HMODULE handle_{};
public:
    Module(){
        wchar_t exe[32768]{};auto n=GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)));
        if(!n||n>=std::size(exe))throw std::runtime_error("SMB: путь приложения недоступен");
        auto path=std::filesystem::path(std::wstring(exe,n)).parent_path()/L"Modules"/L"smb"/L"smb2.dll";
        auto attrs=GetFileAttributesW(path.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))throw std::runtime_error("SMB: локальный модуль отсутствует");
        handle_=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!handle_)throw std::runtime_error("SMB: локальный нативный модуль не загружен");
    }
    ~Module(){if(handle_)FreeLibrary(handle_);}
    Module(const Module&)=delete;Module& operator=(const Module&)=delete;
    template<class T>T proc(const char* name){auto p=GetProcAddress(handle_,name);if(!p)throw std::runtime_error("SMB: несовместимый модуль");return reinterpret_cast<T>(p);}
};
#define SMB_APIS(X) X(smb2_init_context) X(smb2_destroy_context) X(smb2_set_version) X(smb2_set_seal) X(smb2_set_sign) X(smb2_set_security_mode) X(smb2_set_authentication) X(smb2_set_timeout) X(smb2_set_user) X(smb2_set_domain) X(smb2_set_password) X(smb2_set_workstation) X(smb2_connect_share_async) X(smb2_get_dialect) X(smb2_get_fd) X(smb2_which_events) X(smb2_service) X(smb2_opendir_async) X(smb2_readdir) X(smb2_closedir) X(smb2_disconnect_share_async) X(smb2_get_libsmb2Version) X(smb2_open_async) X(smb2_fstat_async) X(smb2_pread_async) X(smb2_get_max_read_size) X(smb2_close_async)
struct Api{
    Module lib;
#define DECLARE(n) decltype(&::n) n=nullptr;
    SMB_APIS(DECLARE)
#undef DECLARE
    Api(){
        if(lib.proc<int(*)()>("contour_smb2_hardened_abi")()!=1)throw std::runtime_error("SMB: усиленная версия модуля не подтверждена");
#define BIND(n) n=lib.proc<decltype(n)>(#n);
        SMB_APIS(BIND)
#undef BIND
        smb2_libversion v{};smb2_get_libsmb2Version(&v);
        if(v.major_version!=7||v.minor_version!=0||v.patch_version!=0)throw std::runtime_error("SMB: версия ABI не поддерживается");
    }
};
#undef SMB_APIS
struct Result{bool done=false;int status=0;void* data=nullptr;};
void complete(smb2_context*,int status,void* data,void* arg){auto& r=*static_cast<Result*>(arg);r.done=true;r.status=status;r.data=data;}
struct Session{
    Api& api;Result result{};smb2_context* ctx=nullptr;
    explicit Session(Api& a):api(a),ctx(a.smb2_init_context()){if(!ctx)throw std::runtime_error("SMB: не удалось создать защищённый контекст");}
    ~Session(){if(ctx)api.smb2_destroy_context(ctx);}
    Session(const Session&)=delete;Session& operator=(const Session&)=delete;
    void begin(){result={};}
    int wait(int started,std::stop_token stop,Clock::time_point deadline,const char* stage,bool byte_count=false){
        if(started<0)throw std::runtime_error(std::string("SMB: не удалось начать ")+stage);
        while(!result.done){
            if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
            if(Clock::now()>=deadline)throw std::runtime_error(std::string("SMB: время ожидания истекло · ")+stage);
            auto fd=api.smb2_get_fd(ctx);if(fd==INVALID_SOCKET)throw std::runtime_error(std::string("SMB: канал закрыт · ")+stage);
            WSAPOLLFD poll{fd,static_cast<SHORT>(api.smb2_which_events(ctx)),0};
            int n=WSAPoll(&poll,1,100);if(n==SOCKET_ERROR)throw std::runtime_error(std::string("SMB: ошибка сокета · ")+stage);
            if(api.smb2_service(ctx,poll.revents)<0&&!result.done)throw std::runtime_error(std::string("SMB: ошибка защищённого соединения · ")+stage);
        }
        if((byte_count?result.status<0:result.status!=0))throw std::runtime_error(std::string("SMB: отказ или ошибка · ")+stage+" · код "+std::to_string(result.status));
        if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
        return result.status;
    }
};
std::uint16_t connect(Session& s,const SmbEndpoint& endpoint,const std::string& password,std::stop_token stop,Clock::time_point deadline){
    auto& api=s.api;
    api.smb2_set_version(s.ctx,SMB2_VERSION_ANY3);api.smb2_set_sign(s.ctx,1);api.smb2_set_seal(s.ctx,1);
    api.smb2_set_security_mode(s.ctx,SMB2_NEGOTIATE_SIGNING_ENABLED|SMB2_NEGOTIATE_SIGNING_REQUIRED);
    api.smb2_set_authentication(s.ctx,SMB2_SEC_NTLMSSP);api.smb2_set_timeout(s.ctx,5);
    api.smb2_set_user(s.ctx,endpoint.user.c_str());api.smb2_set_domain(s.ctx,endpoint.domain.c_str());
    api.smb2_set_workstation(s.ctx,"Contour");api.smb2_set_password(s.ctx,password.c_str());
    s.begin();s.wait(api.smb2_connect_share_async(s.ctx,endpoint.host.c_str(),endpoint.share.c_str(),nullptr,complete,&s.result),stop,deadline,"подключение и аутентификация SMB3");
    auto d=api.smb2_get_dialect(s.ctx);if(d!=SMB2_VERSION_0300&&d!=SMB2_VERSION_0302&&d!=SMB2_VERSION_0311)throw std::runtime_error("SMB: сервер не согласовал SMB3");
    return d;
}
void disconnect(Session& s,std::stop_token stop,Clock::time_point deadline){
    s.begin();s.wait(s.api.smb2_disconnect_share_async(s.ctx,complete,&s.result),stop,std::min(deadline,Clock::now()+std::chrono::seconds(3)),"закрытие ресурса");
}
constexpr std::uint64_t max_file=256ull*1024*1024;
class LocalOutput{
    std::filesystem::path file_,part_;HANDLE h_=INVALID_HANDLE_VALUE;
public:
    explicit LocalOutput(std::filesystem::path path):file_(std::move(path)){
        if(file_.empty()||std::filesystem::exists(file_))throw std::runtime_error("SMB: выберите новый локальный файл");
        std::random_device random;
        for(unsigned i=0;i<8;i++){part_=file_;part_+=L".smb-part-"+std::to_wstring(random())+L"-"+std::to_wstring(random());h_=CreateFileW(part_.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(h_!=INVALID_HANDLE_VALUE)return;if(GetLastError()!=ERROR_ALREADY_EXISTS&&GetLastError()!=ERROR_FILE_EXISTS)break;}
        part_.clear();throw std::runtime_error("SMB: не удалось создать временный файл");
    }
    ~LocalOutput(){if(h_!=INVALID_HANDLE_VALUE)CloseHandle(h_);if(!part_.empty())DeleteFileW(part_.c_str());}
    void write(const std::uint8_t* data,DWORD count){DWORD n=0;if(!WriteFile(h_,data,count,&n,nullptr)||n!=count)throw std::runtime_error("SMB: локальная запись не завершена");}
    void finish(){if(!FlushFileBuffers(h_))throw std::runtime_error("SMB: не удалось подтвердить запись");CloseHandle(h_);h_=INVALID_HANDLE_VALUE;
        if(!MoveFileExW(part_.c_str(),file_.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("SMB: целевой путь занят; перезапись запрещена");part_.clear();}
};
}
SmbClient::SmbClient(SmbEndpoint endpoint,std::string password):endpoint_(std::move(endpoint)),password_(std::move(password)){
    try{
        endpoint_=smb_endpoint(endpoint_.host,std::to_string(endpoint_.port),endpoint_.share,endpoint_.domain,endpoint_.user);
        if(password_.empty()||password_.size()>1024||password_.find('\0')!=std::string::npos)throw std::invalid_argument("SMB: введите пароль явной учётной записи");
        // Until independently validated, no nonstandard port/UNC semantics.
        if(endpoint_.port!=445)throw std::invalid_argument("SMB: прямой TCP-порт 445 обязателен");
    }catch(...){erase(password_);throw;}
}
SmbClient::~SmbClient(){erase(password_);}
SmbListing SmbClient::list(std::string relative,std::stop_token stop)const{
    const auto parts=smb_path(relative);relative=smb_join(parts);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    Winsock network;Api api;Session s(api);const auto deadline=Clock::now()+std::chrono::seconds(20);
    auto d=connect(s,endpoint_,password_,stop,deadline);
    SmbListing out{d,relative,{},0};
    s.begin();s.wait(api.smb2_opendir_async(s.ctx,relative.c_str(),complete,&s.result),stop,deadline,"чтение папки");
    auto* dir=static_cast<smb2dir*>(s.result.data);if(!dir)throw std::runtime_error("SMB: пустой дескриптор папки");
    struct CloseDir{Session& s;smb2dir* dir;~CloseDir(){if(dir)s.api.smb2_closedir(s.ctx,dir);}} close{s,dir};
    unsigned total=0;
    while(auto* entry=api.smb2_readdir(s.ctx,dir)){
        if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
        if(++total>4096)throw std::runtime_error("SMB: превышен предел списка");
        if(!entry->name){++out.omitted;continue;}
        std::string_view name(entry->name);if(name=="."||name=="..")continue;
        if(entry->st.smb2_attributes&SMB2_FILE_ATTRIBUTE_REPARSE_POINT){++out.omitted;continue;}
        const auto type=entry->st.smb2_type;if(type!=SMB2_TYPE_FILE&&type!=SMB2_TYPE_DIRECTORY){++out.omitted;continue;}
        try{out.entries.push_back({smb_component(name),type==SMB2_TYPE_DIRECTORY,entry->st.smb2_size});}
        catch(const std::invalid_argument&){++out.omitted;}
    }
    api.smb2_closedir(s.ctx,dir);close.dir=nullptr;
    disconnect(s,stop,deadline);
    std::sort(out.entries.begin(),out.entries.end(),[](const auto& a,const auto& b){return a.directory!=b.directory?a.directory>b.directory:a.name<b.name;});
    return out;
}
std::uint64_t SmbClient::download(std::string directory,const SmbEntry& entry,const std::filesystem::path& target,std::stop_token stop)const{
    if(entry.directory||entry.size>max_file)throw std::invalid_argument("SMB: обычный файл до 256 МБ");
    if(target.empty()||std::filesystem::exists(target))throw std::runtime_error("SMB: выберите новый локальный файл");
    auto parts=smb_path(directory);parts.push_back(smb_component(entry.name));auto path=smb_join(parts);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    std::array<std::uint8_t,65536> buffer{};smb2_stat_64 before{},after{};
    Winsock network;Api api;Session s(api);const auto deadline=Clock::now()+std::chrono::seconds(120);
    connect(s,endpoint_,password_,stop,deadline);
    s.begin();s.wait(api.smb2_open_async(s.ctx,path.c_str(),O_RDONLY,complete,&s.result),stop,deadline,"открытие файла только для чтения");
    auto* fh=static_cast<smb2fh*>(s.result.data);if(!fh)throw std::runtime_error("SMB: файл не открыт");
    s.begin();s.wait(api.smb2_fstat_async(s.ctx,fh,&before,complete,&s.result),stop,deadline,"проверка файла");
    if(before.smb2_type!=SMB2_TYPE_FILE||before.smb2_attributes&SMB2_FILE_ATTRIBUTE_REPARSE_POINT||before.smb2_size!=entry.size||before.smb2_size>max_file)
        throw std::runtime_error("SMB: тип или размер файла изменился, скачивание отменено");
    const auto block=std::min<std::uint32_t>(static_cast<std::uint32_t>(buffer.size()),api.smb2_get_max_read_size(s.ctx));
    if(!block)throw std::runtime_error("SMB: сервер не предоставил размер блока");
    LocalOutput out(target);std::uint64_t offset=0;
    while(offset<before.smb2_size){
        const auto count=static_cast<std::uint32_t>(std::min<std::uint64_t>(block,before.smb2_size-offset));
        s.begin();auto got=s.wait(api.smb2_pread_async(s.ctx,fh,buffer.data(),count,offset,complete,&s.result),stop,deadline,"чтение файла",true);
        if(got<=0||static_cast<std::uint32_t>(got)>count)throw std::runtime_error("SMB: неполный или некорректный блок файла");
        out.write(buffer.data(),static_cast<DWORD>(got));offset+=static_cast<unsigned>(got);
    }
    s.begin();s.wait(api.smb2_fstat_async(s.ctx,fh,&after,complete,&s.result),stop,deadline,"повторная проверка файла");
    if(after.smb2_type!=SMB2_TYPE_FILE||after.smb2_attributes&SMB2_FILE_ATTRIBUTE_REPARSE_POINT||after.smb2_size!=before.smb2_size||after.smb2_ino!=before.smb2_ino||after.smb2_mtime!=before.smb2_mtime||after.smb2_mtime_nsec!=before.smb2_mtime_nsec)
        throw std::runtime_error("SMB: файл изменился во время передачи");
    s.begin();s.wait(api.smb2_close_async(s.ctx,fh,complete,&s.result),stop,deadline,"закрытие файла");disconnect(s,stop,deadline);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");out.finish();return offset;
}
}
