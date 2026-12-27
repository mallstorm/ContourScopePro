#include "contour/site_watch_win.hpp"
#include "contour/platform.hpp"
#include "contour/seo.hpp"
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>
namespace contour {
namespace {
struct Internet{HINTERNET h{};explicit Internet(HINTERNET value):h(value){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
[[noreturn]] void fail(const char* stage){throw std::runtime_error(std::string(stage)+" (Windows "+std::to_string(GetLastError())+")");}
std::string header(HINTERNET req,DWORD query){std::array<wchar_t,4097> b{};DWORD n=static_cast<DWORD>(b.size()*sizeof(wchar_t));if(!WinHttpQueryHeaders(req,query,WINHTTP_HEADER_NAME_BY_INDEX,b.data(),&n,WINHTTP_NO_HEADER_INDEX))return {};return utf8(std::wstring(b.data()));}
std::optional<int> certificate_days(HINTERNET request){
    PCCERT_CONTEXT cert=nullptr;DWORD size=sizeof(cert);
    if(!WinHttpQueryOption(request,WINHTTP_OPTION_SERVER_CERT_CONTEXT,&cert,&size)||!cert)return {};
    struct Cert{PCCERT_CONTEXT p;~Cert(){CertFreeCertificateContext(p);}} owner{cert};
    if(!cert->pCertInfo)return {};
    FILETIME now{};GetSystemTimeAsFileTime(&now);ULARGE_INTEGER end{},start{};
    end.LowPart=cert->pCertInfo->NotAfter.dwLowDateTime;end.HighPart=cert->pCertInfo->NotAfter.dwHighDateTime;
    start.LowPart=now.dwLowDateTime;start.HighPart=now.dwHighDateTime;
    if(end.QuadPart<start.QuadPart)return 0;
    auto days=(end.QuadPart-start.QuadPart)/864000000000ULL;if(days>36500)return {};return static_cast<int>(days);
}
std::string sha256(std::string_view text){
    if(text.empty()||text.size()>4*1024*1024)return {};
    BCRYPT_ALG_HANDLE algorithm=nullptr;if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return {};
    struct Algo{BCRYPT_ALG_HANDLE h;~Algo(){BCryptCloseAlgorithmProvider(h,0);}} owner{algorithm};
    std::array<unsigned char,32> digest{};
    if(BCryptHash(algorithm,nullptr,0,reinterpret_cast<PUCHAR>(const_cast<char*>(text.data())),static_cast<ULONG>(text.size()),digest.data(),static_cast<ULONG>(digest.size()))<0)return {};
    static constexpr char chars[]="0123456789abcdef";std::string out;out.reserve(64);for(auto b:digest){out+=chars[b>>4];out+=chars[b&15];}return out;
}
}
std::optional<WatchSample> probe_site_watch(const SiteWatch& watch,std::stop_token stop){
    WatchSample sample;sample.time=watch_now();sample.expected_code=watch.rule.expected_code;const auto begun=std::chrono::steady_clock::now(),deadline=begun+std::chrono::seconds(25);
    auto elapsed=[&]{return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-begun).count();};
    auto check=[&]{if(stop.stop_requested()||std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("Проверка остановлена или истекло время");};
    try{
        check();auto root=Url::parse(validate_watch_target(watch.target));auto current=root;
        Internet session(WinHttpOpen(L"ContourScopePro/Windows monitor",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));if(!session.h)fail("WinHTTP");
        if(!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))fail("Тайм-аут WinHTTP");
        Internet connection(WinHttpConnect(session.h,wide(root.host).c_str(),root.port,0));if(!connection.h)fail("Соединение");
        for(unsigned hop=0;hop<=3;++hop){
            check();const auto path=wide(current.path);
            Internet req(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,current.secure()?WINHTTP_FLAG_SECURE:0));if(!req.h)fail("HTTP-запрос");
            DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))fail("Политика HTTP");
            sample.http_code=0;sample.cert_days.reset();
            if(!WinHttpSendRequest(req.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)){check();fail("HTTP/TLS");}
            check();DWORD code=0,n=sizeof(code);if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&code,&n,WINHTTP_NO_HEADER_INDEX))fail("Код HTTP");
            sample.http_code=static_cast<int>(code);sample.elapsed_ms=elapsed();if(current.secure())sample.cert_days=certificate_days(req.h);
            if(code>=300&&code<400){auto next=same_origin_link(current,header(req.h,WINHTTP_QUERY_LOCATION));if(next&&hop<3&&next->string()!=current.string()&&next->path.find('%')==std::string::npos){current=*next;continue;}sample.verdict=PageStatus::redirect;sample.detail="Перенаправление за пределы разрешённого origin или лимита";return sample;}
            auto mime=header(req.h,WINHTTP_QUERY_CONTENT_TYPE);auto end=mime.find(';');if(end!=std::string::npos)mime.resize(end);mime=trim(mime);std::transform(mime.begin(),mime.end(),mime.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            std::string body;bool complete=false;
            if(code>=200&&code<300&&(!watch.rule.marker.empty()||watch.watch_content)){
                std::array<char,16384> buffer{};while(true){check();DWORD got=0;if(!WinHttpReadData(req.h,buffer.data(),static_cast<DWORD>(buffer.size()),&got)){check();break;}if(!got){complete=true;break;}if(body.size()+got>2*1024*1024)break;body.append(buffer.data(),got);}
            }
            sample.verdict=watch.rule.evaluate(sample.http_code,body,complete);
            if(watch.watch_content&&sample.verdict==PageStatus::success&&complete&&(mime=="text/html"||mime=="application/xhtml+xml"||mime=="text/plain"))sample.content_hash=sha256(normalized_page_text(body,mime!="text/plain"));
            if(sample.verdict==PageStatus::no_content)sample.detail="Полное тело ответа не получено";
            else if(watch.watch_content&&sample.verdict==PageStatus::success&&sample.content_hash.empty())sample.detail="Статический текст не подтверждён";
            return sample;
        }
    }catch(const std::exception& e){
        if(stop.stop_requested())return {};
        sample.elapsed_ms=elapsed();sample.verdict=sample.http_code?watch.rule.evaluate(sample.http_code,"",false):PageStatus::no_http;sample.detail=e.what();
    }catch(...){if(stop.stop_requested())return {};sample.elapsed_ms=elapsed();sample.verdict=PageStatus::no_http;sample.detail="Ошибка мониторинга";}
    if(stop.stop_requested())return {};
    return sample;
}
}
