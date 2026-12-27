#include <winsock2.h>
#include <windows.h>
#include <curl/curl.h>
#include "contour/raw_stream_win.hpp"
#include "contour/domain.hpp"
#include "contour/lan_plan.hpp"
#include "contour/platform.hpp"
#include <algorithm>
#include <stdexcept>
#include <thread>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
void ensure(std::stop_token stop){if(stop.stop_requested())throw std::runtime_error("Отменено");}
template<typename T>void option(CURL* p,CURLoption name,T value){if(curl_easy_setopt(p,name,value)!=CURLE_OK)throw std::runtime_error("TCP/TLS: невозможно применить настройки");}
struct Runtime{Runtime(){if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("TCP/TLS: libcurl не инициализирован");}~Runtime(){curl_global_cleanup();}};
int progress(void* p,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<std::stop_token*>(p)->stop_requested()?1:0;}
void delay(Clock::time_point deadline,std::stop_token stop){
    ensure(stop);
    auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now());
    if(remaining.count()>0)std::this_thread::sleep_for(std::min(remaining,std::chrono::milliseconds(20)));
}
}
struct RawStream::Impl{
    CURL* handle=nullptr;
    Impl(){static Runtime runtime;handle=curl_easy_init();if(!handle)throw std::runtime_error("TCP/TLS: не удалось создать соединение");}
    ~Impl(){curl_easy_cleanup(handle);}
};
RawStream::RawStream(std::string host,unsigned short port,bool tls,std::stop_token stop):impl_(std::make_unique<Impl>()){
    ensure(stop);if(host.empty()||host.size()>253||!port||host.find_first_of("/?#@ \\%\t\r\n")!=std::string::npos)throw std::invalid_argument("TCP/TLS: укажите сервер и порт");
    auto url=Url::parse("https://"+host+":"+std::to_string(port)+"/");
    auto dns_host=url.host;while(!dns_host.empty()&&dns_host.back()=='.')dns_host.pop_back();
    if(dns_host=="onion"||dns_host=="i2p"||dns_host.ends_with(".onion")||dns_host.ends_with(".i2p"))throw std::invalid_argument("TCP/TLS: адрес скрытой сети нельзя отправлять в системный DNS");
    if(!tls){auto ip=Subnet4::ip(url.host);if(Subnet4::text(ip)!=url.host||((ip>>24)!=127&&!private_lan_ipv4(ip)))throw std::invalid_argument("TCP без TLS: только частный IPv4/loopback");}
    auto h=url.host.find(':')==std::string::npos?url.host:"["+url.host+"]";
    auto origin=std::string(tls?"https://":"http://")+h+":"+std::to_string(port)+"/";
    auto p=impl_->handle;option(p,CURLOPT_URL,origin.c_str());option(p,CURLOPT_PROTOCOLS_STR,tls?"https":"http");
    option(p,CURLOPT_PROXY,"");option(p,CURLOPT_NOPROXY,"*");option(p,CURLOPT_FOLLOWLOCATION,0L);
    option(p,CURLOPT_CONNECT_ONLY,1L);option(p,CURLOPT_CONNECTTIMEOUT_MS,6000L);option(p,CURLOPT_TIMEOUT_MS,8000L);
    option(p,CURLOPT_NOSIGNAL,1L);option(p,CURLOPT_SSL_ENABLE_ALPN,0L);option(p,CURLOPT_HTTP_VERSION,static_cast<long>(CURL_HTTP_VERSION_1_1));
    if(tls){option(p,CURLOPT_SSL_VERIFYPEER,1L);option(p,CURLOPT_SSL_VERIFYHOST,2L);option(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));}
    option(p,CURLOPT_XFERINFOFUNCTION,progress);option(p,CURLOPT_XFERINFODATA,&stop);option(p,CURLOPT_NOPROGRESS,0L);
    const auto rc=curl_easy_perform(p);ensure(stop);option(p,CURLOPT_NOPROGRESS,1L);option(p,CURLOPT_XFERINFODATA,static_cast<void*>(nullptr));
    if(rc==CURLE_PEER_FAILED_VERIFICATION||rc==CURLE_SSL_CONNECT_ERROR||rc==CURLE_SSL_CACERT_BADFILE)throw std::runtime_error("TCP/TLS: сертификат или TLS не подтверждён");
    if(rc!=CURLE_OK)throw std::runtime_error("TCP/TLS: соединение не установлено ("+std::to_string(rc)+")");
}
RawStream::~RawStream()=default;
void RawStream::send(std::span<const std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout){
    auto deadline=Clock::now()+timeout;while(!data.empty()){ensure(stop);if(Clock::now()>=deadline)throw std::runtime_error("TCP/TLS: истекло время отправки");
        std::size_t n=0;auto rc=curl_easy_send(impl_->handle,data.data(),data.size(),&n);
        if(rc==CURLE_AGAIN){delay(deadline,stop);continue;}if(rc!=CURLE_OK||!n||n>data.size())throw std::runtime_error("TCP/TLS: отправка не завершена");
        data=data.subspan(n);
    }
}
std::size_t RawStream::receive(std::span<std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout){
    if(data.empty())return 0;auto deadline=Clock::now()+timeout;
    do{ensure(stop);std::size_t n=0;auto rc=curl_easy_recv(impl_->handle,data.data(),data.size(),&n);
        if(rc==CURLE_OK){if(!n||n>data.size())throw std::runtime_error("TCP/TLS: соединение закрыто");return n;}
        if(rc!=CURLE_AGAIN)throw std::runtime_error("TCP/TLS: ошибка чтения");delay(deadline,stop);
    }while(Clock::now()<deadline);return 0;
}
}
