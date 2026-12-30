#include "contour/component_audit_win.hpp"
#include "contour/domain.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <vector>
#include <algorithm>
#include <string_view>
#include <cwctype>
namespace contour {
namespace {
struct Handle{HANDLE h=INVALID_HANDLE_VALUE;~Handle(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}};
struct Algorithm{BCRYPT_ALG_HANDLE h{};~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}};
struct Hash{BCRYPT_HASH_HANDLE h{};~Hash(){if(h)BCryptDestroyHash(h);}};
enum class Location{ok,missing,unsafe};
bool equal_path(const std::filesystem::path& a,const std::filesystem::path& b){const auto x=a.wstring(),y=b.wstring();return CompareStringOrdinal(x.c_str(),-1,y.c_str(),-1,TRUE)==CSTR_EQUAL;}
bool under_path(const std::filesystem::path& file,const std::filesystem::path& root){auto i=file.begin(),j=root.begin();for(;j!=root.end();++j,++i){if(i==file.end()||!equal_path(*i,*j))return false;}return true;}
bool safe_components(const std::filesystem::path& file){
    for(const auto& part:file.relative_path()){
        auto name=part.wstring();if(name.empty()||name==L"."||name==L".."||name.find(L':')!=std::wstring::npos||name.back()==L'.'||name.back()==L' ')return false;
        auto stem=name.substr(0,name.find(L'.'));std::transform(stem.begin(),stem.end(),stem.begin(),[](wchar_t ch){return static_cast<wchar_t>(towupper(ch));});
        if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||(stem.size()==4&&(stem.starts_with(L"COM")||stem.starts_with(L"LPT"))&&stem[3]>=L'1'&&stem[3]<=L'9'))return false;
    }return true;
}
bool local_syntax(std::filesystem::path& file){
    // Validate the actual raw spelling before the Win32 absolute-path helper
    // can trim a trailing dot/space or normalize a traversal. This audit and
    // safe export accept concrete local files, not dot-relative components.
    const auto initial=file.root_name().wstring();if(!initial.empty()&&(initial.size()!=2||initial[1]!=L':'||!file.has_root_directory()))return false;
    if(!safe_components(file))return false;
    std::error_code error;file=std::filesystem::absolute(file,error).lexically_normal().make_preferred();if(error||file.root_name().wstring().size()!=2||file.root_name().wstring()[1]!=L':')return false;
    const auto drive=GetDriveTypeW(file.root_path().c_str());if(drive!=DRIVE_FIXED&&drive!=DRIVE_REMOVABLE&&drive!=DRIVE_CDROM&&drive!=DRIVE_RAMDISK)return false;
    return safe_components(file);
}
Location location_attributes(const std::filesystem::path& file,bool directory){
    auto current=file.root_path();for(const auto& part:file.relative_path()){current/=part;const auto attrs=GetFileAttributesW(current.c_str());if(attrs==INVALID_FILE_ATTRIBUTES){const auto code=GetLastError();return code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND?Location::missing:Location::unsafe;}if(attrs&FILE_ATTRIBUTE_REPARSE_POINT)return Location::unsafe;}
    const auto attrs=GetFileAttributesW(file.c_str());return attrs!=INVALID_FILE_ATTRIBUTES&&bool(attrs&FILE_ATTRIBUTE_DIRECTORY)==directory?Location::ok:Location::unsafe;
}
Location local_location(std::filesystem::path& file,bool directory=false){
    if(!local_syntax(file))return Location::unsafe;
    const auto first=location_attributes(file,directory);if(first!=Location::ok)return first;
    // Windows TEMP and module paths may use existing 8.3 aliases. Expand only
    // after proving the original components are local and not reparse points.
    std::array<wchar_t,32768> long_name{};const auto count=GetLongPathNameW(file.c_str(),long_name.data(),static_cast<DWORD>(long_name.size()));
    if(!count||count>=long_name.size())return Location::unsafe;
    std::filesystem::path expanded(std::wstring(long_name.data(),count));if(!local_syntax(expanded)||location_attributes(expanded,directory)!=Location::ok)return Location::unsafe;
    file=std::move(expanded);return Location::ok;
}
bool final_matches(HANDLE h,const std::filesystem::path& expected){
    std::array<wchar_t,32768> final{};const auto n=GetFinalPathNameByHandleW(h,final.data(),static_cast<DWORD>(final.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);if(!n||n>=final.size())return false;
    std::wstring value(final.data(),n);if(value.starts_with(L"\\\\?\\"))value.erase(0,4);
    if(value.size()<3||value[1]!=L':'||value[2]!=L'\\'||value.find(L':',2)!=std::wstring::npos)return false;
    std::filesystem::path normalized(value);if(!local_syntax(normalized))return false;return equal_path(normalized,expected);
}
std::optional<ComponentFileIdentity> identity(HANDLE h,const std::filesystem::path& expected){
    BY_HANDLE_FILE_INFORMATION data{};if(h==INVALID_HANDLE_VALUE||GetFileType(h)!=FILE_TYPE_DISK||!GetFileInformationByHandle(h,&data)||(data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!final_matches(h,expected))return {};
    return ComponentFileIdentity{(static_cast<std::uint64_t>(data.nFileSizeHigh)<<32)|data.nFileSizeLow,(static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime)<<32)|data.ftLastWriteTime.dwLowDateTime,(static_cast<std::uint64_t>(data.nFileIndexHigh)<<32)|data.nFileIndexLow,data.dwVolumeSerialNumber};
}
bool same_object(const ComponentFileIdentity& a,const ComponentFileIdentity& b){return a.volume==b.volume&&a.file_index==b.file_index;}
bool digest_text(const std::string& text){return text.size()==64&&std::all_of(text.begin(),text.end(),[](char ch){return (ch>='0'&&ch<='9')||(ch>='a'&&ch<='f');});}
std::string hex(const std::array<unsigned char,32>& digest){constexpr char digits[]="0123456789abcdef";std::string result;result.reserve(64);for(auto b:digest){result+=digits[b>>4];result+=digits[b&15];}return result;}
}
std::optional<ComponentFileIdentity> component_file_identity(const std::filesystem::path& input){
    try{auto file=input;if(local_location(file)!=Location::ok)return {};Handle h;h.h=CreateFileW(file.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);return identity(h.h,file);}catch(...){return {};}
}
ComponentAuditReceipt audit_component_file(const std::filesystem::path& input,const std::string& expected,std::stop_token stop){
    ComponentAuditReceipt result;result.expected_sha=expected;auto finish=[&](ComponentAuditState state){result.state=state;result.observed_at=utc_now();return result;};
    try{
        if(stop.stop_requested())return finish(ComponentAuditState::cancelled);
        auto file=input;const auto location=local_location(file);if(location==Location::missing)return finish(ComponentAuditState::missing);if(location!=Location::ok)return finish(ComponentAuditState::unreadable);
        Handle handle;handle.h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        result.identity=identity(handle.h,file);if(!result.identity||result.identity->size>256ull*1024*1024)return finish(ComponentAuditState::unreadable);
        if(!digest_text(expected))return finish(ComponentAuditState::unverified);
        Algorithm alg;if(BCryptOpenAlgorithmProvider(&alg.h,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return finish(ComponentAuditState::unreadable);
        DWORD bytes=0,got=0;if(BCryptGetProperty(alg.h,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&bytes),sizeof(bytes),&got,0)<0||got!=sizeof(bytes)||!bytes||bytes>1024*1024)return finish(ComponentAuditState::unreadable);
        std::vector<unsigned char> object(bytes);Hash hash;if(BCryptCreateHash(alg.h,&hash.h,object.data(),bytes,nullptr,0,0)<0)return finish(ComponentAuditState::unreadable);
        std::array<unsigned char,65536> chunk{};std::uint64_t total=0;
        for(;;){if(stop.stop_requested())return finish(ComponentAuditState::cancelled);DWORD read=0;if(!ReadFile(handle.h,chunk.data(),static_cast<DWORD>(chunk.size()),&read,nullptr))return finish(ComponentAuditState::unreadable);if(!read)break;total+=read;if(total>result.identity->size||BCryptHashData(hash.h,chunk.data(),read,0)<0)return finish(ComponentAuditState::unreadable);}
        if(stop.stop_requested())return finish(ComponentAuditState::cancelled);
        if(total!=result.identity->size||identity(handle.h,file)!=result.identity)return finish(ComponentAuditState::changed);
        std::array<unsigned char,32> digest{};if(BCryptFinishHash(hash.h,digest.data(),static_cast<ULONG>(digest.size()),0)<0)return finish(ComponentAuditState::unreadable);result.observed_sha=hex(digest);
        return finish(result.observed_sha==expected?ComponentAuditState::matched:ComponentAuditState::mismatch);
    }catch(...){return finish(ComponentAuditState::unreadable);}
}
bool safe_project_export_destination(const std::filesystem::path& input,const std::filesystem::path& data_input,const std::filesystem::path& app_input){
    try{
        auto file=input;auto data=data_input;auto app=app_input;
        if(!local_syntax(file)||!equal_path(file.extension(),L".json")||local_location(data,true)!=Location::ok||local_location(app,true)!=Location::ok)return false;
        auto parent=file.parent_path();if(local_location(parent,true)!=Location::ok)return false;file=parent/file.filename();
        auto existing=file;const auto state=local_location(existing);if(state==Location::ok)file=existing;else if(state!=Location::missing)return false;if(!equal_path(file.extension(),L".json"))return false;
        auto exact_directory=[](const std::filesystem::path& path){Handle h;h.h=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);return h.h!=INVALID_HANDLE_VALUE&&final_matches(h.h,path);};if(!exact_directory(data)||!exact_directory(app)||under_path(file,app/L"Modules"))return false;
        const std::vector<std::filesystem::path> protected_files={data/L"contour.sqlite3",data/L"contour.sqlite3-wal",data/L"contour.sqlite3-shm",app/L"Contour.exe",app/L"ContourRouteHost.exe",app/L"ContourQrCameraHost.exe",app/L"build-manifest.json",app/L"manifest.json",app/L"Modules"/L"xray"/L"xray.exe",app/L"Modules"/L"xray"/L"wintun.dll",app/L"Modules"/L"dpi"/L"ciadpi.exe",app/L"Modules"/L"sing-box"/L"sing-box.exe",app/L"Modules"/L"tor"/L"tor"/L"tor.exe",app/L"Modules"/L"tor"/L"tor.exe",app/L"Modules"/L"i2p"/L"i2pd.exe",app/L"Modules"/L"modules.json",app/L"Modules"/L"dns-registry.json",app/L"Modules"/L"uce-registry.json"};
        for(const auto& path:protected_files)if(equal_path(file,path))return false;
        // Compare the opened directory with the expanded expected path, and
        // reject aliases into protected trees before accepting missing files.
        if(!exact_directory(parent))return false;
        if(state==Location::missing)return true;const auto current=component_file_identity(file);if(!current)return false;
        for(const auto& p:protected_files)if(auto protected_id=component_file_identity(p);protected_id&&same_object(*current,*protected_id))return false;
        return true;
    }catch(...){return false;}
}
std::string component_audit_label(ComponentAuditState state){switch(state){case ComponentAuditState::missing:return "Файл отсутствует";case ComponentAuditState::unreadable:return "Файл недоступен";case ComponentAuditState::unverified:return "Нет эталона сборки";case ComponentAuditState::matched:return "SHA-256 совпал";case ComponentAuditState::mismatch:return "SHA-256 не совпал";case ComponentAuditState::cancelled:return "Проверка отменена";case ComponentAuditState::changed:return "Файл изменился";}return "Не измерено";}
}
