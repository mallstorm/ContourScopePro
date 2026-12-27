#include "contour/smb_win.hpp"
#include <winsock2.h>
#include <windows.h>
#include <fcntl.h>
#include <ctime>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>
#include <bcrypt.h>
#include <cstring>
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
#define SMB_APIS(X) X(smb2_init_context) X(smb2_destroy_context) X(smb2_set_version) X(smb2_set_seal) X(smb2_set_sign) X(smb2_set_security_mode) X(smb2_set_authentication) X(smb2_set_timeout) X(smb2_set_user) X(smb2_set_domain) X(smb2_set_password) X(smb2_set_workstation) X(smb2_connect_share_async) X(smb2_get_dialect) X(smb2_get_fd) X(smb2_which_events) X(smb2_service) X(smb2_opendir_async) X(smb2_readdir) X(smb2_closedir) X(smb2_disconnect_share_async) X(smb2_get_libsmb2Version) X(smb2_open_async) X(smb2_fstat_async) X(smb2_pread_async) X(smb2_get_max_read_size) X(smb2_close_async) X(smb2_cmd_create_async) X(smb2_cmd_close_async) X(smb2_cmd_write_async) X(smb2_cmd_flush_async) X(smb2_cmd_query_info_async) X(smb2_cmd_set_info_async) X(smb2_queue_pdu) X(smb2_free_data) X(smb2_get_max_write_size)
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
struct Result{bool done=false;int status=0;void* data=nullptr;
    std::array<std::uint8_t,SMB2_FD_SIZE> file{};std::uint32_t attrs=0,action=0,written=0;std::uint64_t size=0,inode=0;bool directory=false,delete_pending=false,received=false;std::uint64_t modified=0,modified_nsec=0;
    decltype(&::smb2_free_data) free_data=nullptr;};
using FileId=std::array<std::uint8_t,SMB2_FD_SIZE>;
void created(smb2_context*,int status,void* data,void* arg){auto& r=*static_cast<Result*>(arg);if(!status&&data){auto* p=static_cast<smb2_create_reply*>(data);std::copy_n(p->file_id,SMB2_FD_SIZE,r.file.begin());r.attrs=p->file_attributes;r.action=p->create_action;r.size=p->end_of_file;r.received=true;}r.status=status;r.done=true;}
void written(smb2_context*,int status,void* data,void* arg){auto& r=*static_cast<Result*>(arg);if(!status&&data){r.written=static_cast<smb2_write_reply*>(data)->count;r.received=true;}r.status=status;r.done=true;}
void queried(smb2_context* context,int status,void* data,void* arg){auto& r=*static_cast<Result*>(arg);if(!status&&data){auto* q=static_cast<smb2_query_info_reply*>(data);if(q->output_buffer){auto* p=static_cast<smb2_file_all_info*>(q->output_buffer);r.attrs=p->basic.file_attributes;r.size=p->standard.end_of_file;r.inode=p->index_number;r.directory=p->standard.directory!=0;r.delete_pending=p->standard.delete_pending!=0;r.modified=p->basic.last_write_time.tv_sec;r.modified_nsec=static_cast<std::uint64_t>(p->basic.last_write_time.tv_usec)*1000;r.received=true;r.free_data(context,q->output_buffer);}}r.status=status;r.done=true;}

void complete(smb2_context*,int status,void* data,void* arg){auto& r=*static_cast<Result*>(arg);r.done=true;r.status=status;r.data=data;}
struct Session{
    Api& api;Result result{};smb2_context* ctx=nullptr;
    explicit Session(Api& a):api(a),ctx(a.smb2_init_context()){if(!ctx)throw std::runtime_error("SMB: не удалось создать защищённый контекст");}
    ~Session(){if(ctx)api.smb2_destroy_context(ctx);}
    Session(const Session&)=delete;Session& operator=(const Session&)=delete;
    void begin(){result={};result.free_data=api.smb2_free_data;}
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
void raw_wait(Session& s,smb2_pdu* pdu,std::stop_token stop,Clock::time_point deadline,const char* label){
    if(!pdu)throw std::runtime_error(std::string("SMB: не удалось сформировать ")+label);
    s.api.smb2_queue_pdu(s.ctx,pdu);s.wait(0,stop,deadline,label);
}
Result open_raw(Session& s,const std::string& path,std::uint32_t access,std::uint32_t share,std::uint32_t disposition,bool directory,std::stop_token stop,Clock::time_point deadline){
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    smb2_create_request req{};req.requested_oplock_level=SMB2_OPLOCK_LEVEL_NONE;req.impersonation_level=SMB2_IMPERSONATION_IMPERSONATION;req.desired_access=access;req.share_access=share;req.create_disposition=disposition;
    req.create_options=(directory?SMB2_FILE_DIRECTORY_FILE:SMB2_FILE_NON_DIRECTORY_FILE)|SMB2_FILE_OPEN_REPARSE_POINT;req.name=path.c_str();
    if(disposition==SMB2_FILE_CREATE)req.file_attributes=directory?SMB2_FILE_ATTRIBUTE_DIRECTORY:SMB2_FILE_ATTRIBUTE_NORMAL;
    s.begin();raw_wait(s,s.api.smb2_cmd_create_async(s.ctx,&req,created,&s.result),stop,deadline,"открытие объекта без перехода по ссылкам");
    auto r=s.result;if(!r.received||std::all_of(r.file.begin(),r.file.end(),[](auto n){return n==0;})||std::all_of(r.file.begin(),r.file.end(),[](auto n){return n==255;})||(r.attrs&SMB2_FILE_ATTRIBUTE_REPARSE_POINT)||((r.attrs&SMB2_FILE_ATTRIBUTE_DIRECTORY)!=0)!=directory||
       r.action!=(disposition==SMB2_FILE_CREATE?2u:1u))throw std::runtime_error("SMB: сервер не подтвердил обычный объект и ожидаемое действие");
    return r;
}
void close_raw(Session& s,const FileId& file,std::stop_token stop,Clock::time_point deadline){
    smb2_close_request req{};std::copy(file.begin(),file.end(),req.file_id);s.begin();raw_wait(s,s.api.smb2_cmd_close_async(s.ctx,&req,complete,&s.result),stop,deadline,"закрытие дескриптора");
}
Result query_raw(Session& s,const FileId& file,std::stop_token stop,Clock::time_point deadline){
    smb2_query_info_request req{};req.info_type=SMB2_0_INFO_FILE;req.file_info_class=SMB2_FILE_ALL_INFORMATION;req.output_buffer_length=65536;
    std::copy(file.begin(),file.end(),req.file_id);s.begin();raw_wait(s,s.api.smb2_cmd_query_info_async(s.ctx,&req,queried,&s.result),stop,deadline,"проверка идентичности объекта");
    if(!s.result.received||s.result.delete_pending||s.result.attrs&SMB2_FILE_ATTRIBUTE_REPARSE_POINT)throw std::runtime_error("SMB: объект не подтверждён или является ссылкой");
    return s.result;
}
std::vector<FileId> pin_directories(Session& s,const std::vector<std::string>& parts,std::stop_token stop,Clock::time_point deadline){
    std::vector<FileId> pins;std::vector<std::string> prefix;
    // Keep every ancestor open without share-write/delete. A concurrent rename or
    // conversion into a junction must not redirect a later create/change.
    for(const auto& part:parts){prefix.push_back(part);auto r=open_raw(s,smb_join(prefix),SMB2_FILE_READ_ATTRIBUTES|SMB2_FILE_LIST_DIRECTORY,SMB2_FILE_SHARE_READ,SMB2_FILE_OPEN,true,stop,deadline);pins.push_back(r.file);}
    return pins;
}
void verify_pins(Session& s,const std::vector<FileId>& pins,std::stop_token stop,Clock::time_point deadline){for(const auto& file:pins){auto info=query_raw(s,file,stop,deadline);if(!info.directory||!info.inode)throw std::runtime_error("SMB: каталог пути не подтверждён");}}
void close_pins(Session& s,const std::vector<FileId>& pins,std::stop_token stop,Clock::time_point deadline){for(auto it=pins.rbegin();it!=pins.rend();++it)close_raw(s,*it,stop,deadline);}
void permit_parent_rename(Session& s,const std::vector<std::string>& parts,std::vector<FileId>& pins,std::stop_token stop,Clock::time_point deadline){
    if(parts.empty())return;
    if(pins.size()!=parts.size())throw std::runtime_error("SMB: не подтверждён каталог назначения");
    // Windows FileRenameInformation opens the destination directory with FILE_ADD_FILE.
    // Our original read-only-sharing pin would prohibit that open. Keep deny-delete
    // continuous: acquire a second pin on the exact same directory, with share-write,
    // verify its stable ID and non-reparse type, then release the original pin.
    // Only do this when the ordinary child file is already held without share-delete;
    // a directory containing that file cannot be converted into a reparse point on NTFS.
    // Other ancestors remain pinned. This is not a guarantee against a malicious server
    // or all concurrent attribute-only writes on arbitrary remote file systems.
    auto original=pins.back();auto before=query_raw(s,original,stop,deadline);
    if(!before.directory||!before.inode)throw std::runtime_error("SMB: не подтверждён ID каталога назначения");
    auto replacement=open_raw(s,smb_join(parts),SMB2_FILE_LIST_DIRECTORY|SMB2_FILE_READ_ATTRIBUTES,SMB2_FILE_SHARE_READ|SMB2_FILE_SHARE_WRITE,SMB2_FILE_OPEN,true,stop,deadline);
    auto after=query_raw(s,replacement.file,stop,deadline);if(!after.directory||after.inode!=before.inode)throw std::runtime_error("SMB: каталог назначения изменился");
    close_raw(s,original,stop,deadline);pins.back()=replacement.file;
}
void rename_raw(Session& s,const FileId& file,std::string path,std::stop_token stop,Clock::time_point deadline){
    std::replace(path.begin(),path.end(),'/','\\');smb2_file_rename_info name{};name.replace_if_exist=0;name.file_name=reinterpret_cast<const std::uint8_t*>(path.c_str());
    smb2_set_info_request req{};req.info_type=SMB2_0_INFO_FILE;req.file_info_class=SMB2_FILE_RENAME_INFORMATION;req.input_data=&name;std::copy(file.begin(),file.end(),req.file_id);
    s.begin();raw_wait(s,s.api.smb2_cmd_set_info_async(s.ctx,&req,complete,&s.result),stop,deadline,"переименование без перезаписи");
}
void delete_raw(Session& s,const FileId& file,std::stop_token stop,Clock::time_point deadline){
    smb2_file_disposition_info info{};info.delete_pending=1;smb2_set_info_request req{};req.info_type=SMB2_0_INFO_FILE;req.file_info_class=SMB2_FILE_DISPOSITION_INFORMATION;req.input_data=&info;std::copy(file.begin(),file.end(),req.file_id);
    s.begin();raw_wait(s,s.api.smb2_cmd_set_info_async(s.ctx,&req,complete,&s.result),stop,deadline,"удаление выбранного дескриптора");
}
void require_same(const Result& r,const SmbEntry& entry){
    if(!entry.inode||!r.inode||r.inode!=entry.inode||r.directory!=entry.directory||r.size!=entry.size||r.modified!=entry.modified||r.modified_nsec!=entry.modified_nsec)
        throw std::runtime_error("SMB: объект изменился или сервер не предоставил стабильный ID; обновите список");
}
class LocalInput{
    HANDLE h_=INVALID_HANDLE_VALUE;std::uint64_t size_=0;BY_HANDLE_FILE_INFORMATION before_{};
public:
    explicit LocalInput(const std::filesystem::path& path){
        if(path.empty())throw std::runtime_error("SMB: выберите локальный файл");
        h_=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(h_==INVALID_HANDLE_VALUE)throw std::runtime_error("SMB: локальный файл недоступен");
        BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(h_,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||GetFileType(h_)!=FILE_TYPE_DISK){CloseHandle(h_);h_=INVALID_HANDLE_VALUE;throw std::runtime_error("SMB: обычный локальный файл без ссылки обязателен");}
        before_=info;size_=(static_cast<std::uint64_t>(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
        if(size_>max_file){CloseHandle(h_);h_=INVALID_HANDLE_VALUE;throw std::runtime_error("SMB: предел файла 256 МБ");}
    }
    ~LocalInput(){if(h_!=INVALID_HANDLE_VALUE)CloseHandle(h_);}
    std::uint64_t size()const{return size_;}
    void verify_unchanged()const{BY_HANDLE_FILE_INFORMATION after{};if(!GetFileInformationByHandle(h_,&after)||after.nFileSizeHigh!=before_.nFileSizeHigh||after.nFileSizeLow!=before_.nFileSizeLow||after.nFileIndexHigh!=before_.nFileIndexHigh||after.nFileIndexLow!=before_.nFileIndexLow||after.ftLastWriteTime.dwHighDateTime!=before_.ftLastWriteTime.dwHighDateTime||after.ftLastWriteTime.dwLowDateTime!=before_.ftLastWriteTime.dwLowDateTime)throw std::runtime_error("SMB: локальный источник изменился во время передачи");}
    void read(std::uint8_t* data,DWORD count){DWORD n=0;if(!ReadFile(h_,data,count,&n,nullptr)||n!=count)throw std::runtime_error("SMB: локальный файл изменился либо недоступен");}
};
std::string temp_component(){std::array<std::uint8_t,16> b{};if(BCryptGenRandom(nullptr,b.data(),static_cast<ULONG>(b.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("SMB: генератор случайных чисел недоступен");
    constexpr char hex[]="0123456789abcdef";std::string out="Contour-part-";for(auto x:b){out+=hex[x>>4];out+=hex[x&15];}return out+".tmp";}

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
    auto ancestors=parts;if(!ancestors.empty())ancestors.pop_back();auto pins=pin_directories(s,ancestors,stop,deadline);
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
        try{out.entries.push_back({smb_component(name),type==SMB2_TYPE_DIRECTORY,entry->st.smb2_size,entry->st.smb2_ino,entry->st.smb2_mtime,entry->st.smb2_mtime_nsec});}
        catch(const std::invalid_argument&){++out.omitted;}
    }
    api.smb2_closedir(s.ctx,dir);close.dir=nullptr;close_pins(s,pins,stop,deadline);
    disconnect(s,stop,deadline);
    std::sort(out.entries.begin(),out.entries.end(),[](const auto& a,const auto& b){return a.directory!=b.directory?a.directory>b.directory:a.name<b.name;});
    return out;
}
std::uint64_t SmbClient::download(std::string directory,const SmbEntry& entry,const std::filesystem::path& target,std::stop_token stop)const{
    if(entry.directory||entry.size>max_file)throw std::invalid_argument("SMB: обычный файл до 256 МБ");
    if(target.empty()||std::filesystem::exists(target))throw std::runtime_error("SMB: выберите новый локальный файл");
    auto ancestors=smb_path(directory);auto parts=ancestors;parts.push_back(smb_component(entry.name));auto path=smb_join(parts);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    std::array<std::uint8_t,65536> buffer{};smb2_stat_64 before{},after{};
    Winsock network;Api api;Session s(api);const auto deadline=Clock::now()+std::chrono::seconds(120);
    connect(s,endpoint_,password_,stop,deadline);auto pins=pin_directories(s,ancestors,stop,deadline);
    s.begin();s.wait(api.smb2_open_async(s.ctx,path.c_str(),O_RDONLY,complete,&s.result),stop,deadline,"открытие файла только для чтения");
    auto* fh=static_cast<smb2fh*>(s.result.data);if(!fh)throw std::runtime_error("SMB: файл не открыт");
    s.begin();s.wait(api.smb2_fstat_async(s.ctx,fh,&before,complete,&s.result),stop,deadline,"проверка файла");
    if(before.smb2_type!=SMB2_TYPE_FILE||before.smb2_attributes&SMB2_FILE_ATTRIBUTE_REPARSE_POINT||before.smb2_size!=entry.size||(entry.inode&&before.smb2_ino!=entry.inode)||before.smb2_size>max_file)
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
    s.begin();s.wait(api.smb2_close_async(s.ctx,fh,complete,&s.result),stop,deadline,"закрытие файла");close_pins(s,pins,stop,deadline);disconnect(s,stop,deadline);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");out.finish();return offset;
}
std::uint64_t SmbClient::upload(std::string directory,std::string name,const std::filesystem::path& local,std::stop_token stop)const{
    auto parts=smb_path(directory);auto target=parts;target.push_back(smb_component(name));auto final_path=smb_join(target);auto temporary=parts;temporary.push_back(temp_component());auto tmp_path=smb_join(temporary);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    LocalInput input(local);std::array<std::uint8_t,65536> bytes{};Winsock network;Api api;Session s(api);const auto deadline=Clock::now()+std::chrono::seconds(120);connect(s,endpoint_,password_,stop,deadline);
    auto pins=pin_directories(s,parts,stop,deadline);verify_pins(s,pins,stop,deadline);FileId remote{};bool opened=false,rename_attempted=false,published=false;
    try{
        auto r=open_raw(s,tmp_path,SMB2_FILE_WRITE_DATA|SMB2_FILE_READ_ATTRIBUTES|SMB2_DELETE,0,SMB2_FILE_CREATE,false,stop,deadline);remote=r.file;opened=true;verify_pins(s,pins,stop,deadline);
        if(r.size)throw std::runtime_error("SMB: новый временный файл не пуст");
        auto block=std::min<std::uint32_t>(65536,api.smb2_get_max_write_size(s.ctx));if(!block)throw std::runtime_error("SMB: сервер не предоставил размер блока");
        std::uint64_t offset=0;
        while(offset<input.size()){
            if(stop.stop_requested())throw std::runtime_error("SMB: отменено");auto count=static_cast<std::uint32_t>(std::min<std::uint64_t>(block,input.size()-offset));input.read(bytes.data(),count);std::uint32_t sent=0;
            while(sent<count){smb2_write_request req{};req.length=count-sent;req.offset=offset+sent;req.buf=bytes.data()+sent;std::copy(remote.begin(),remote.end(),req.file_id);s.begin();
                raw_wait(s,api.smb2_cmd_write_async(s.ctx,&req,0,written,&s.result),stop,deadline,"запись временного файла");
                if(!s.result.received||!s.result.written||s.result.written>req.length)throw std::runtime_error("SMB: сервер не подтвердил блок");sent+=s.result.written;}
            offset+=count;
        }
        input.verify_unchanged();smb2_flush_request flush{};std::copy(remote.begin(),remote.end(),flush.file_id);s.begin();raw_wait(s,api.smb2_cmd_flush_async(s.ctx,&flush,complete,&s.result),stop,deadline,"подтверждение записи");
        auto info=query_raw(s,remote,stop,deadline);if(info.directory||info.size!=input.size())throw std::runtime_error("SMB: размер на сервере не совпадает");
        if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
        permit_parent_rename(s,parts,pins,stop,deadline);verify_pins(s,pins,stop,deadline);
        if(stop.stop_requested())throw std::runtime_error("SMB: отменено");rename_attempted=true;rename_raw(s,remote,final_path,{},deadline);published=true;
        close_raw(s,remote,{},deadline);opened=false;close_pins(s,pins,{},deadline);disconnect(s,{},deadline);return offset;
    }catch(const std::exception& e){
        bool cleaned=false;
        // Never delete by path. If rename was sent but its reply was lost, the
        // final filename may already exist; do not delete that handle blindly.
        if(opened&&s.result.done&&!published&&(!rename_attempted||s.result.status!=0)){
            try{auto short_deadline=Clock::now()+std::chrono::seconds(5);delete_raw(s,remote,{},short_deadline);close_raw(s,remote,{},short_deadline);cleaned=true;}catch(...){}
        }
        if(published)throw std::runtime_error("SMB: новое имя подтверждено, но завершение сеанса не подтверждено; обновите список");
        if(cleaned)throw std::runtime_error(std::string(e.what())+" · временный файл удалён по дескриптору");
        if(rename_attempted)throw std::runtime_error(std::string(e.what())+" · результат публикации не подтверждён; обновите список, временное имя "+temporary.back());
        throw std::runtime_error(std::string(e.what())+" · возможно остался временный файл "+temporary.back()+"; исходные файлы не перезаписывались");
    }
}
void SmbClient::mkdir(std::string directory,std::string name,std::stop_token stop)const{
    auto parts=smb_path(directory);auto target=parts;target.push_back(smb_component(name));auto path=smb_join(target);if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    Winsock network;Api api;Session s(api);auto deadline=Clock::now()+std::chrono::seconds(30);connect(s,endpoint_,password_,stop,deadline);auto pins=pin_directories(s,parts,stop,deadline);verify_pins(s,pins,stop,deadline);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    auto r=open_raw(s,path,SMB2_FILE_READ_ATTRIBUTES|SMB2_DELETE,0,SMB2_FILE_CREATE,true,{},deadline);try{verify_pins(s,pins,{},deadline);}catch(...){if(s.result.done)try{delete_raw(s,r.file,{},Clock::now()+std::chrono::seconds(5));close_raw(s,r.file,{},Clock::now()+std::chrono::seconds(5));}catch(...){}throw;}close_raw(s,r.file,{},deadline);close_pins(s,pins,{},deadline);disconnect(s,{},deadline);
}
void SmbClient::rename(std::string directory,const SmbEntry& entry,std::string new_name,std::stop_token stop)const{
    if(!entry.inode)throw std::runtime_error("SMB: для изменения необходим стабильный ID из списка");
    auto parts=smb_path(directory),from=parts,to=parts;from.push_back(smb_component(entry.name));to.push_back(smb_component(new_name));if(from==to)throw std::invalid_argument("SMB: новое имя совпадает");
    Winsock network;Api api;Session s(api);auto deadline=Clock::now()+std::chrono::seconds(30);connect(s,endpoint_,password_,stop,deadline);auto pins=pin_directories(s,parts,stop,deadline);
    auto r=open_raw(s,smb_join(from),SMB2_FILE_READ_ATTRIBUTES|SMB2_DELETE,0,SMB2_FILE_OPEN,entry.directory,stop,deadline);require_same(query_raw(s,r.file,stop,deadline),entry);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    permit_parent_rename(s,parts,pins,stop,deadline);verify_pins(s,pins,stop,deadline);
    if(stop.stop_requested())throw std::runtime_error("SMB: отменено");rename_raw(s,r.file,smb_join(to),{},deadline);close_raw(s,r.file,{},deadline);close_pins(s,pins,{},deadline);disconnect(s,{},deadline);
}
void SmbClient::remove(std::string directory,const SmbEntry& entry,std::stop_token stop)const{
    if(!entry.inode)throw std::runtime_error("SMB: для изменения необходим стабильный ID из списка");
    auto parts=smb_path(directory),from=parts;from.push_back(smb_component(entry.name));Winsock network;Api api;Session s(api);auto deadline=Clock::now()+std::chrono::seconds(30);connect(s,endpoint_,password_,stop,deadline);auto pins=pin_directories(s,parts,stop,deadline);
    auto r=open_raw(s,smb_join(from),SMB2_FILE_READ_ATTRIBUTES|SMB2_DELETE,0,SMB2_FILE_OPEN,entry.directory,stop,deadline);require_same(query_raw(s,r.file,stop,deadline),entry);
    // Server enforces an empty directory for classic FILE_DISPOSITION_INFORMATION.
    // No recursion and no deletion by path or of a replacement file.
    verify_pins(s,pins,stop,deadline);if(stop.stop_requested())throw std::runtime_error("SMB: отменено");
    delete_raw(s,r.file,{},deadline);close_raw(s,r.file,{},deadline);close_pins(s,pins,{},deadline);disconnect(s,{},deadline);
}
}
