#include "contour/device_http_win.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <winhttp.h>
#include <array>
#include <chrono>
#include <stdexcept>
#include <charconv>
#include <algorithm>
#include <optional>
namespace contour {
namespace{
struct Internet{HINTERNET h{};~Internet(){if(h)WinHttpCloseHandle(h);}};
struct Secret{std::wstring& s;~Secret(){if(!s.empty())SecureZeroMemory(s.data(),s.size()*sizeof(wchar_t));}};
[[noreturn]] void failure(const char* stage){auto e=GetLastError();if(e==ERROR_WINHTTP_SECURE_FAILURE)throw std::runtime_error("Устройство: TLS-сертификат не подтверждён");throw std::runtime_error(std::string(stage)+" · Windows "+std::to_string(e));}
bool clean_header(std::string_view h){return h.size()<=8192&&std::none_of(h.begin(),h.end(),[](unsigned char c){return c<32||c>=127;});}
std::optional<std::string> header(HINTERNET r,DWORD q){
    DWORD n=0;if(WinHttpQueryHeaders(r,q,WINHTTP_HEADER_NAME_BY_INDEX,nullptr,&n,WINHTTP_NO_HEADER_INDEX))return {};
    if(GetLastError()!=ERROR_INSUFFICIENT_BUFFER)return {};
    if(n>16*1024)throw std::runtime_error("Устройство: заголовок слишком велик");
    std::wstring value(n/sizeof(wchar_t),0);
    if(!WinHttpQueryHeaders(r,q,WINHTTP_HEADER_NAME_BY_INDEX,value.data(),&n,WINHTTP_NO_HEADER_INDEX))failure("Устройство: заголовок");
    value.resize(n/sizeof(wchar_t));while(!value.empty()&&value.back()==0)value.pop_back();return utf8(value);
}
}
DeviceHttpReply device_http(const DeviceUrl& url,std::string_view method,std::string_view action,std::string_view body,std::stop_token stop,std::string_view auth,std::size_t cap,bool soap12){
    auto checked=local_device_url(url.string());if(checked.scheme!=url.scheme||checked.host!=url.host||checked.port!=url.port||checked.target!=url.target)throw std::invalid_argument("Непроверенный URL устройства");
    if((method!="GET"&&method!="POST")||!clean_header(action)||!clean_header(auth)||body.size()>65536||cap>2*1024*1024||!cap)throw std::invalid_argument("Неверный запрос устройства");
    if(method=="GET"&&!body.empty())throw std::invalid_argument("GET без тела");
    auto start=std::chrono::steady_clock::now();auto check=[&]{if(stop.stop_requested())throw std::runtime_error("Отменено");if(std::chrono::steady_clock::now()-start>std::chrono::seconds(25))throw std::runtime_error("Устройство: истёк предел времени");};check();
    Internet session{WinHttpOpen(L"ContourScopePro local devices",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
    if(!session.h||!WinHttpSetTimeouts(session.h,4000,4000,6000,6000))failure("Устройство: WinHTTP");
    Internet connect{WinHttpConnect(session.h,wide(url.host).c_str(),url.port,0)};if(!connect.h)failure("Устройство: подключение");
    auto path=wide(url.target);auto method_w=wide(std::string(method));Internet req{WinHttpOpenRequest(connect.h,method_w.c_str(),path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,url.secure()?WINHTTP_FLAG_SECURE:0)};
    if(!req.h)failure("Устройство: запрос");
    DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_AUTHENTICATION;
    if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))failure("Устройство: политика перенаправлений");
    std::wstring headers=L"Accept-Encoding: identity\r\n";Secret scrub{headers};
    if(method=="POST"){if(soap12)headers+=L"Content-Type: application/soap+xml; charset=utf-8; action=\""+wide(std::string(action))+L"\"\r\n";else headers+=L"Content-Type: text/xml; charset=utf-8\r\n";}
    if(!action.empty()&&!soap12)headers+=L"SOAPACTION: \""+wide(std::string(action))+L"\"\r\n";
    if(!auth.empty())headers+=L"Authorization: "+wide(std::string(auth))+L"\r\n";
    auto n=static_cast<DWORD>(body.size());
    if(!WinHttpSendRequest(req.h,headers.c_str(),static_cast<DWORD>(headers.size()),body.empty()?WINHTTP_NO_REQUEST_DATA:const_cast<char*>(body.data()),n,n,0))failure("Устройство: отправка");
    check();if(!WinHttpReceiveResponse(req.h,nullptr))failure("Устройство: ответ");
    DeviceHttpReply reply;DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))failure("Устройство: HTTP статус");
    reply.status=status;
    if(status>=300&&status<400)throw std::runtime_error("Устройство: перенаправление не выполняется");
    if(status==401){if(auto a=header(req.h,WINHTTP_QUERY_WWW_AUTHENTICATE))reply.authenticate=std::move(*a);return reply;}
    if((status<200||status>=300)&&!(soap12&&status==500))return reply;
    if(auto enc=header(req.h,WINHTTP_QUERY_CONTENT_ENCODING);enc&&*enc!="identity")throw std::runtime_error("Устройство: сжатый ответ не поддерживается");
    std::optional<std::size_t> expected;
    if(auto length=header(req.h,WINHTTP_QUERY_CONTENT_LENGTH)){std::size_t count=0;auto [end,ec]=std::from_chars(length->data(),length->data()+length->size(),count);if(ec!=std::errc{}||end!=length->data()+length->size()||count>cap)throw std::runtime_error("Устройство: предел Content-Length");expected=count;}
    std::array<char,16384> b{};
    for(;;){check();DWORD received=0;if(!WinHttpReadData(req.h,b.data(),static_cast<DWORD>(b.size()),&received))failure("Устройство: чтение");if(!received)break;
        if(received>cap-reply.body.size())throw std::runtime_error("Устройство: предел ответа");reply.body.append(b.data(),received);}
    if(expected&&*expected!=reply.body.size())throw std::runtime_error("Устройство: неполный ответ");
    return reply;
}
}
