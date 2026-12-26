#pragma once
#include <windows.h>
#include <sddl.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>
#include "contour/domain.hpp"
#include "contour/platform.hpp"
namespace contour::routepipe {
struct Handle {HANDLE h=nullptr;~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}Handle()=default;explicit Handle(HANDLE value):h(value){}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;};
struct Local {HLOCAL p=nullptr;~Local(){if(p)LocalFree(p);}};
inline constexpr std::size_t max_message=512*1024;
inline std::wstring new_name(){
    GUID g{};wchar_t value[40]{};if(FAILED(CoCreateGuid(&g))||!StringFromGUID2(g,value,40))throw std::runtime_error("Pipe identity unavailable");
    return L"\\\\.\\pipe\\ContourRoute-"+std::wstring(value);
}
inline bool valid_name(const std::wstring& name){
    const std::wstring prefix=L"\\\\.\\pipe\\ContourRoute-";
    if(!name.starts_with(prefix)||name.size()!=prefix.size()+38)return false;
    GUID value{};return SUCCEEDED(CLSIDFromString(name.c_str()+prefix.size(),&value));
}
inline std::vector<unsigned char> process_sid(HANDLE process){
    HANDLE raw=nullptr;if(!OpenProcessToken(process,TOKEN_QUERY,&raw))throw std::runtime_error("Pipe peer token unavailable");
    Handle token(raw);DWORD size=0;GetTokenInformation(token.h,TokenUser,nullptr,0,&size);
    if(!size||size>65536)throw std::runtime_error("Pipe peer SID unavailable");
    std::vector<unsigned char> value(size);if(!GetTokenInformation(token.h,TokenUser,value.data(),size,&size))throw std::runtime_error("Pipe peer SID unavailable");
    return value;
}
inline bool same_user(DWORD pid){
    Handle peer(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!peer.h)return false;
    try{auto own=process_sid(GetCurrentProcess()),other=process_sid(peer.h);return EqualSid(reinterpret_cast<TOKEN_USER*>(own.data())->User.Sid,reinterpret_cast<TOKEN_USER*>(other.data())->User.Sid)!=FALSE;}catch(...){return false;}
}
inline std::filesystem::path process_path(DWORD pid){
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process.h)throw std::runtime_error("Pipe peer process unavailable");
    std::vector<wchar_t> value(32768);DWORD count=static_cast<DWORD>(value.size());
    if(!QueryFullProcessImageNameW(process.h,0,value.data(),&count)||!count)throw std::runtime_error("Pipe peer executable unavailable");
    return std::filesystem::path(std::wstring(value.data(),count));
}
inline std::filesystem::path self_path(){
    std::vector<wchar_t> path(32768);auto n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(!n||n>=path.size())throw std::runtime_error("Executable path unavailable");return std::filesystem::path(std::wstring(path.data(),n));
}
inline bool same_path(const std::filesystem::path& a,const std::filesystem::path& b){
    auto x=a.lexically_normal().wstring(),y=b.lexically_normal().wstring();
    return CompareStringOrdinal(x.c_str(),static_cast<int>(x.size()),y.c_str(),static_cast<int>(y.size()),TRUE)==CSTR_EQUAL;
}
inline HANDLE server(const std::wstring& name){
    if(!valid_name(name))throw std::runtime_error("Invalid pipe identity");
    auto user=process_sid(GetCurrentProcess());LPWSTR sid=nullptr;
    if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid,&sid))throw std::runtime_error("Pipe security identity");
    Local sid_mem{sid};std::wstring sddl=L"D:P(A;;GA;;;SY)(A;;GA;;;"+std::wstring(sid)+L")";PSECURITY_DESCRIPTOR raw=nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&raw,nullptr))throw std::runtime_error("Pipe ACL creation");
    Local sd{raw};SECURITY_ATTRIBUTES sa{sizeof(sa),raw,FALSE};
    auto pipe=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,PIPE_TYPE_MESSAGE|PIPE_READMODE_MESSAGE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,65536,65536,0,&sa);
    if(pipe==INVALID_HANDLE_VALUE)throw std::runtime_error("Private pipe creation failed");
    return pipe;
}
enum class Io { ok, timeout, closed, error };
inline Io complete(HANDLE pipe,OVERLAPPED& ov,DWORD& bytes,DWORD limit){
    auto wait=WaitForSingleObject(ov.hEvent,limit);
    if(wait!=WAIT_OBJECT_0){CancelIoEx(pipe,&ov);GetOverlappedResult(pipe,&ov,&bytes,TRUE);return wait==WAIT_TIMEOUT?Io::timeout:Io::error;}
    if(GetOverlappedResult(pipe,&ov,&bytes,FALSE))return Io::ok;
    auto code=GetLastError();return code==ERROR_BROKEN_PIPE||code==ERROR_PIPE_NOT_CONNECTED||code==ERROR_NO_DATA?Io::closed:Io::error;
}
inline Io connect(HANDLE pipe,DWORD limit){
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.h)return Io::error;
    OVERLAPPED ov{};ov.hEvent=event.h;DWORD bytes=0;
    if(ConnectNamedPipe(pipe,&ov))return Io::ok;
    auto code=GetLastError();if(code==ERROR_PIPE_CONNECTED)return Io::ok;
    return code==ERROR_IO_PENDING?complete(pipe,ov,bytes,limit):Io::error;
}
inline Io send_raw(HANDLE pipe,const std::string& payload,DWORD limit=5000){
    if(payload.empty()||payload.size()>max_message)return Io::error;
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.h)return Io::error;
    OVERLAPPED ov{};ov.hEvent=event.h;DWORD bytes=0;
    BOOL ok=WriteFile(pipe,payload.data(),static_cast<DWORD>(payload.size()),&bytes,&ov);
    auto code=ok?Io::ok:GetLastError()==ERROR_IO_PENDING?complete(pipe,ov,bytes,limit):Io::closed;
    return code==Io::ok&&bytes!=payload.size()?Io::error:code;
}
inline Io receive_raw(HANDLE pipe,std::string& payload,DWORD limit){
    payload.assign(max_message,0);Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.h)return Io::error;
    OVERLAPPED ov{};ov.hEvent=event.h;DWORD bytes=0;
    BOOL ok=ReadFile(pipe,payload.data(),static_cast<DWORD>(payload.size()),&bytes,&ov);
    auto code=ok?Io::ok:GetLastError()==ERROR_IO_PENDING?complete(pipe,ov,bytes,limit):GetLastError()==ERROR_MORE_DATA?Io::error:Io::closed;
    if(code!=Io::ok||!bytes){SecureZeroMemory(payload.data(),payload.size());payload.clear();return code==Io::ok?Io::closed:code;}
    payload.resize(bytes);return Io::ok;
}
inline void wipe(Json& value){
    if(value.is_string()){auto& s=value.get_ref<std::string&>();if(!s.empty())SecureZeroMemory(s.data(),s.size());}
    else if(value.is_array()||value.is_object())for(auto& item:value)wipe(item);
}
inline Io send_json(HANDLE pipe,Json value,DWORD limit=5000){
    auto payload=value.dump();auto result=send_raw(pipe,payload,limit);
    if(!payload.empty())SecureZeroMemory(payload.data(),payload.size());wipe(value);return result;
}
inline Io receive_json(HANDLE pipe,Json& value,DWORD limit){
    std::string payload;auto code=receive_raw(pipe,payload,limit);if(code!=Io::ok)return code;
    try{value=Json::parse(payload);}catch(...){code=Io::error;}
    SecureZeroMemory(payload.data(),payload.size());return code;
}
inline HANDLE client(const std::wstring& name,DWORD parent){
    if(!valid_name(name)||!parent)throw std::runtime_error("Invalid pipe parent");
    auto pipe=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
    if(pipe==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open private pipe");
    ULONG pid=0;DWORD mode=PIPE_READMODE_MESSAGE;
    if(!GetNamedPipeServerProcessId(pipe,&pid)||pid!=parent||!same_user(parent)||!SetNamedPipeHandleState(pipe,&mode,nullptr,nullptr)){CloseHandle(pipe);throw std::runtime_error("Private pipe parent identity mismatch");}
    return pipe;
}
}
