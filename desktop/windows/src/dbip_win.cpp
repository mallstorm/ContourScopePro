#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <zlib.h>
#include "contour/dbip_win.hpp"
#include <array>
#include <chrono>
#include <streambuf>
#include <stdexcept>
namespace contour {
namespace {
struct Handle{HANDLE h=INVALID_HANDLE_VALUE;~Handle(){close();}void close(){if(h!=INVALID_HANDLE_VALUE){CloseHandle(h);h=INVALID_HANDLE_VALUE;}}};
struct Internet{HINTERNET h=nullptr;explicit Internet(HINTERNET handle):h(handle){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
void stopped(const std::stop_token& stop){if(stop.stop_requested())throw std::runtime_error("Импорт DB-IP отменён");}
class GzipBuffer:public std::streambuf{
    gzFile file_=nullptr;std::array<char,128*1024> buffer_{};std::uint64_t read_=0,limit_;std::stop_token stop_;
public:
    GzipBuffer(const std::filesystem::path& path,std::uint64_t limit,std::stop_token stop):limit_(limit),stop_(stop){
        file_=gzopen_w(path.c_str(),"rb");if(!file_)throw std::runtime_error("Не удалось открыть CSV/GZIP");
        if(gzbuffer(file_,128*1024)!=0){gzclose(file_);file_=nullptr;throw std::runtime_error("Не удалось настроить чтение GZIP");}
    }
    ~GzipBuffer(){if(file_)gzclose(file_);}
    void finish(){if(file_){const auto rc=gzclose(file_);file_=nullptr;if(rc!=Z_OK)throw std::runtime_error("CSV/GZIP не прошёл проверку целостности");}}
protected:
    int_type underflow()override{
        if(gptr()&&gptr()<egptr())return traits_type::to_int_type(*gptr());
        stopped(stop_);int n=gzread(file_,buffer_.data(),static_cast<unsigned>(buffer_.size()));
        if(n<0)throw std::runtime_error("Повреждённый GZIP");
        if(!n){int err=Z_OK;gzerror(file_,&err);if(err!=Z_OK&&err!=Z_STREAM_END)throw std::runtime_error("Неполный GZIP");return traits_type::eof();}
        read_+=static_cast<unsigned>(n);if(read_>limit_)throw std::runtime_error("Распакованная база превышает допустимый размер");
        setg(buffer_.data(),buffer_.data(),buffer_.data()+n);return traits_type::to_int_type(*gptr());
    }
};
std::wstring random_suffix(){std::array<unsigned char,16> b{};if(BCryptGenRandom(nullptr,b.data(),static_cast<ULONG>(b.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Не удалось создать временный путь");std::wstring out;for(auto v:b){out+=L"0123456789abcdef"[v>>4];out+=L"0123456789abcdef"[v&15];}return out;}
std::string source_version(const std::filesystem::path& csv,DbIpKind kind){
    auto name=csv.filename().wstring();auto prefix=kind==DbIpKind::city?L"dbip-city-lite-":L"dbip-asn-lite-";std::wstring p(prefix);
    if(name.starts_with(p)&&name.size()>=p.size()+7){auto v=name.substr(p.size(),7);if(v[4]==L'-'&&v[0]>=L'2'&&v[0]<=L'9'&&v[1]>=L'0'&&v[1]<=L'9'&&v[2]>=L'0'&&v[2]<=L'9'&&v[3]>=L'0'&&v[3]<=L'9'&&v[5]>=L'0'&&v[5]<=L'1'&&v[6]>=L'0'&&v[6]<=L'9'){auto month=(v[5]-L'0')*10+(v[6]-L'0');if(month>=1&&month<=12)return "local-file/"+std::string(v.begin(),v.end());}}
    return "local-file";
}
}
std::filesystem::path dbip_path(const std::filesystem::path& data_dir,DbIpKind kind){return data_dir/(kind==DbIpKind::city?L"dbip-city.sqlite":L"dbip-asn.sqlite");}
static DbIpStatus install_dbip_impl(const std::filesystem::path& directory,DbIpKind kind,const std::filesystem::path& csv,std::string source,std::stop_token stop,DbIpProgress progress){
    stopped(stop);if(!directory.is_absolute()||directory.root_name().native().size()!=2||!csv.is_absolute()||csv.root_name().native().size()!=2)throw std::runtime_error("Выберите локальный CSV или CSV.GZ");
    auto target_drive=GetDriveTypeW(directory.root_path().c_str());if(target_drive!=DRIVE_FIXED&&target_drive!=DRIVE_REMOVABLE)throw std::runtime_error("Папка DB-IP должна быть на локальном или съёмном диске");
    auto type=GetDriveTypeW(csv.root_path().c_str());if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE&&type!=DRIVE_CDROM&&type!=DRIVE_RAMDISK)throw std::runtime_error("Выберите локальный диск");
    Handle held;held.h=CreateFileW(csv.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    BY_HANDLE_FILE_INFORMATION before{};if(held.h==INVALID_HANDLE_VALUE||GetFileType(held.h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(held.h,&before)||(before.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))throw std::runtime_error("DB-IP: требуется обычный файл, без ссылок");
    const bool city=kind==DbIpKind::city;const std::uint64_t size=(static_cast<std::uint64_t>(before.nFileSizeHigh)<<32)|before.nFileSizeLow;
    if(!size||size>(city?768ull*1024*1024:128ull*1024*1024))throw std::runtime_error("Размер выбранного файла DB-IP превышает лимит");
    auto dirattr=GetFileAttributesW(directory.c_str());if(dirattr==INVALID_FILE_ATTRIBUTES||!(dirattr&FILE_ATTRIBUTE_DIRECTORY)||(dirattr&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Папка данных недоступна");
    ULARGE_INTEGER available{};if(!GetDiskFreeSpaceExW(directory.c_str(),&available,nullptr,nullptr)||available.QuadPart<(city?4ull*1024*1024*1024:768ull*1024*1024))throw std::runtime_error(city?"Для City DB-IP требуется не менее 4 ГБ свободного места":"Для ASN DB-IP требуется не менее 768 МБ свободного места");
    auto target=dbip_path(directory,kind);auto attr=GetFileAttributesW(target.c_str());if(attr!=INVALID_FILE_ATTRIBUTES&&(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))throw std::runtime_error("Целевая база не является обычным файлом");
    auto staging=target;staging+=L".stage-"+random_suffix();
    try{
        GzipBuffer gzip(csv,city?2ull*1024*1024*1024:256ull*1024*1024,stop);std::istream input(&gzip);input.exceptions(std::ios::badbit);
        auto status=build_dbip_staging(staging,kind,input,std::move(source),stop,progress);gzip.finish();
        BY_HANDLE_FILE_INFORMATION after{};if(!GetFileInformationByHandle(held.h,&after)||before.dwVolumeSerialNumber!=after.dwVolumeSerialNumber||before.nFileIndexHigh!=after.nFileIndexHigh||before.nFileIndexLow!=after.nFileIndexLow||before.nFileSizeHigh!=after.nFileSizeHigh||before.nFileSizeLow!=after.nFileSizeLow||CompareFileTime(&before.ftLastWriteTime,&after.ftLastWriteTime)!=0)throw std::runtime_error("Исходный файл изменился");
        stopped(stop);if(progress)progress(status.rows,"Атомарная установка");stopped(stop);
        if(!MoveFileExW(staging.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Не удалось заменить базу. Предыдущая база сохранена.");
        return status;
    }catch(...){std::error_code ignored;std::filesystem::remove(staging,ignored);throw;}
}
DbIpStatus install_dbip_file(const std::filesystem::path& directory,DbIpKind kind,const std::filesystem::path& csv,std::stop_token stop,DbIpProgress progress){
    return install_dbip_impl(directory,kind,csv,source_version(csv,kind),stop,std::move(progress));
}
namespace {
std::wstring wide_ascii(const std::string& text){return {text.begin(),text.end()};}
DbIpDownload download_dbip(const std::filesystem::path& directory,DbIpKind kind,const std::wstring& host,INTERNET_PORT port,const std::vector<std::string>& months,const std::string& provenance,std::stop_token stop,DbIpProgress progress){
    stopped(stop);const bool city=kind==DbIpKind::city;
    if(!directory.is_absolute()||directory.root_name().native().size()!=2)throw std::runtime_error("Папка DB-IP должна быть локальной");
    auto drive=GetDriveTypeW(directory.root_path().c_str());auto attrs=GetFileAttributesW(directory.c_str());
    if((drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE)||attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Папка DB-IP недоступна");
    std::optional<DbIpStatus> previous;
    auto target=dbip_path(directory,kind);auto target_attrs=GetFileAttributesW(target.c_str());
    if(target_attrs!=INVALID_FILE_ATTRIBUTES){
        if(target_attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("Целевая база не является обычным файлом");
        try{previous=dbip_status(target,kind);}catch(...){}
    }
    // Newer monthly files are checked in order; a validated installed official receipt avoids another download.
    Internet session(WinHttpOpen(L"ContourScopePro/Windows DB-IP",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session.h||!WinHttpSetTimeouts(session.h,12000,15000,15000,20000))throw std::runtime_error("WinHTTP DB-IP недоступен");
    Internet connection(WinHttpConnect(session.h,host.c_str(),port,0));if(!connection.h)throw std::runtime_error("Нет соединения DB-IP");
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(20);
    for(const auto& month:months){
        stopped(stop);const auto source=provenance+"/"+month;
        if(previous&&previous->source==source){if(progress)progress(previous->rows,"Проверка установленной версии");try{auto checked=dbip_status(target,kind,true,stop);return {checked,false};}catch(...){stopped(stop);previous.reset();}}
        const auto path=wide_ascii(std::string("/free/dbip-")+(city?"city":"asn")+"-lite-"+month+".csv.gz");
        if(progress)progress(0,"Проверка версии "+month);
        Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
        if(!request.h)throw std::runtime_error("Не удалось создать запрос DB-IP");
        DWORD features=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&features,sizeof(features)))throw std::runtime_error("Не удалось установить политику HTTPS");
        if(!WinHttpSendRequest(request.h,L"Accept-Encoding: identity\r\n",static_cast<DWORD>(-1L),WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(request.h,nullptr))throw std::runtime_error("HTTPS DB-IP: соединение или сертификат не подтверждены");
        DWORD code=0,code_size=sizeof(code);if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&code,&code_size,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("DB-IP: статус HTTP недоступен");
        if(code==404)continue;
        if(code!=200)throw std::runtime_error("DB-IP: HTTP "+std::to_string(code)+"; редиректы не разрешены");
        const std::uint64_t cap=city?768ull*1024*1024:128ull*1024*1024;DWORD expected=0,n=sizeof(expected);
        bool has_size=WinHttpQueryHeaders(request.h,WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&expected,&n,WINHTTP_NO_HEADER_INDEX)!=FALSE;
        if(has_size&&(expected<2||expected>cap))throw std::runtime_error("DB-IP: размер загрузки вне лимита");
        ULARGE_INTEGER available{};if(!GetDiskFreeSpaceExW(directory.c_str(),&available,nullptr,nullptr)||available.QuadPart<(city?5ull*1024*1024*1024:1024ull*1024*1024))throw std::runtime_error(city?"Для загрузки и установки City требуется не менее 5 ГБ свободного места":"Для загрузки и установки ASN требуется не менее 1 ГБ свободного места");
        auto temp=target;temp+=L".download-"+random_suffix()+L".gz";
        Handle file;file.h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(file.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось создать временный файл DB-IP");
        try{
            std::uint64_t total=0,last_progress=0;std::array<unsigned char,128*1024> buffer{};std::array<unsigned char,2> magic{};
            for(;;){stopped(stop);if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("DB-IP: превышено время загрузки");
                DWORD read=0;if(!WinHttpReadData(request.h,buffer.data(),static_cast<DWORD>(buffer.size()),&read))throw std::runtime_error("DB-IP: загрузка прервана");if(!read)break;
                if(read>cap-total)throw std::runtime_error("DB-IP: превышен размер загрузки");
                for(unsigned j=0;j<read&&total+j<2;++j)magic[static_cast<size_t>(total+j)]=buffer[j];
                for(DWORD offset=0;offset<read;){DWORD written=0;if(!WriteFile(file.h,buffer.data()+offset,read-offset,&written,nullptr)||!written)throw std::runtime_error("DB-IP: не удалось записать файл");offset+=written;}
                total+=read;if(progress&&(total-last_progress>=1024*1024)){progress(total,"Скачано байт");last_progress=total;}
            }
            if(total<2||magic[0]!=0x1f||magic[1]!=0x8b||(has_size&&total!=expected)||!FlushFileBuffers(file.h))throw std::runtime_error("DB-IP: неполная загрузка или неверный GZIP");
            file.close();stopped(stop);if(progress)progress(total,"GZIP получен, импорт");
            auto installed=install_dbip_impl(directory,kind,temp,source,stop,progress);std::error_code ignored;std::filesystem::remove(temp,ignored);return {installed,true};
        }catch(...){file.close();std::error_code ignored;std::filesystem::remove(temp,ignored);throw;}
    }
    throw std::runtime_error("DB-IP: доступная месячная версия не найдена");
}
}
DbIpDownload download_dbip_latest(const std::filesystem::path& directory,DbIpKind kind,std::stop_token stop,DbIpProgress progress){
    SYSTEMTIME now{};GetSystemTime(&now);return download_dbip(directory,kind,L"download.db-ip.com",INTERNET_DEFAULT_HTTPS_PORT,dbip_months(now.wYear,now.wMonth),"official",stop,std::move(progress));
}
DbIpDownload download_dbip_fixture(const std::filesystem::path& directory,DbIpKind kind,unsigned short port,std::stop_token stop,DbIpProgress progress){
    wchar_t ci[8]{},environment[32]{};if(!port||GetEnvironmentVariableW(L"GITHUB_ACTIONS",ci,8)!=4||std::wstring(ci)!=L"true"||GetEnvironmentVariableW(L"RUNNER_ENVIRONMENT",environment,32)!=13||std::wstring(environment)!=L"github-hosted")throw std::runtime_error("DB-IP fixture requires disposable hosted CI");
    return download_dbip(directory,kind,L"127.0.0.1",port,dbip_months(2026,12),"fixture",stop,std::move(progress));
}
}
