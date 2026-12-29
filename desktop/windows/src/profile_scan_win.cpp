#include "contour/profile_scan_win.hpp"
#include "contour/dns_health.hpp"
#include "contour/subscription.hpp"
#include "contour/ip_lookup.hpp"
#include "contour/ip_lookup_win.hpp"
#include <set>
#include <map>
#include <string_view>
#include <cstring>
#include "contour/platform.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <curl/curl.h>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <mutex>
#include <algorithm>
#include <cctype>
#include <array>
#include <future>
namespace contour {
namespace {
struct CurlRuntime {CURLcode result=curl_global_init(CURL_GLOBAL_DEFAULT);~CurlRuntime(){if(result==CURLE_OK)curl_global_cleanup();}};
CurlRuntime& curl_runtime(){static CurlRuntime runtime;return runtime;}
struct Easy {CURL* h=curl_easy_init();~Easy(){if(h)curl_easy_cleanup(h);}Easy(const Easy&)=delete;Easy()=default;};
struct Secret {std::string s;~Secret(){if(!s.empty())SecureZeroMemory(s.data(),s.size());}};
struct RequestContext {
    std::stop_token stop;
    unsigned short port=0;
    std::string body;
    bool overflow=false,blocked_socket=false,attempted_socket=false;const GatewayProbeBinding* binding=nullptr;
    bool bounded_prefix=false;std::size_t observed_bytes=0;
    std::string expected_marker,marker_tail;bool marker_seen=false;std::array<unsigned char,12> payload_tail{};std::size_t payload_tail_size=0;
};
constexpr std::size_t body_limit=65536;
size_t write_body(char* ptr,size_t size,size_t count,void* context){
    auto& c=*static_cast<RequestContext*>(context);
    if(size&&count>body_limit/size){c.overflow=true;return 0;}
    const auto bytes=size*count;
    if(c.bounded_prefix){constexpr std::size_t max_transfer=2*1024*1024;if(bytes>max_transfer-c.observed_bytes){c.overflow=true;return 0;}c.observed_bytes+=bytes;try{
        const std::string_view chunk(ptr,bytes);c.body.append(ptr,std::min(bytes,body_limit-c.body.size()));
        if(!c.expected_marker.empty()&&!c.marker_seen){
            const auto keep=c.expected_marker.size()-1;auto boundary=c.marker_tail;boundary.append(chunk.substr(0,std::min(chunk.size(),keep)));
            c.marker_seen=chunk.find(c.expected_marker)!=std::string_view::npos||boundary.find(c.expected_marker)!=std::string::npos;
            if(c.marker_seen)c.marker_tail.clear();else if(chunk.size()>=keep)c.marker_tail.assign(chunk.substr(chunk.size()-keep));else{c.marker_tail.append(chunk);if(c.marker_tail.size()>keep)c.marker_tail.erase(0,c.marker_tail.size()-keep);}
        }
        const auto tail=c.payload_tail.size();if(bytes>=tail){std::memcpy(c.payload_tail.data(),ptr+bytes-tail,tail);c.payload_tail_size=tail;}else if(bytes){const auto retained=std::min(c.payload_tail_size,tail-bytes);std::memmove(c.payload_tail.data(),c.payload_tail.data()+c.payload_tail_size-retained,retained);std::memcpy(c.payload_tail.data()+retained,ptr,bytes);c.payload_tail_size=retained+bytes;}
    }catch(...){c.overflow=true;return 0;}return bytes;}
    if(bytes>body_limit-c.body.size()){c.overflow=true;return 0;}
    c.body.append(ptr,bytes);return bytes;
}
int progress(void* context,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<RequestContext*>(context)->stop.stop_requested()?1:0;}
// The networking library is incapable of opening a socket to any destination other than
// this exact local, PID-checked Xray or ByeDPI ingress. Enforced before connect(), not after HTTP.
curl_socket_t open_socket(void* context,curlsocktype purpose,struct curl_sockaddr* address){
    auto& c=*static_cast<RequestContext*>(context);
    if(!c.binding||!c.binding->valid()||purpose!=CURLSOCKTYPE_IPCXN||!address||address->family!=AF_INET||address->socktype!=SOCK_STREAM||address->addrlen<sizeof(sockaddr_in)){
        c.blocked_socket=true;return CURL_SOCKET_BAD;
    }
    const auto* a=reinterpret_cast<const sockaddr_in*>(&address->addr);
    if(a->sin_addr.s_addr!=htonl(INADDR_LOOPBACK)||ntohs(a->sin_port)!=c.port){c.blocked_socket=true;return CURL_SOCKET_BAD;}
    c.attempted_socket=true;return socket(address->family,address->socktype,address->protocol);
}
template<class T>void set(CURL* h,CURLoption key,T value){if(curl_easy_setopt(h,key,value)!=CURLE_OK)throw std::runtime_error("Не удалось задать параметры проверки");}
struct Cancelled{};
}
std::vector<std::size_t> profile_scan_indices(std::size_t count,std::optional<std::size_t> selected){if(selected){if(*selected>=count)throw std::out_of_range("Selected profile is no longer available");return {*selected};}std::vector<std::size_t> indices;indices.reserve(count);for(std::size_t i=0;i<count;++i)indices.push_back(i);return indices;}
std::string profile_stage_label(const ProfileStage& stage){switch(stage.state){case ProfileStageState::confirmed:return stage.ms?"Подтверждено · "+std::to_string(*stage.ms)+" мс":"Подтверждено";case ProfileStageState::failed:return stage.ms?"Не пройдено · "+std::to_string(*stage.ms)+" мс":"Не пройдено";case ProfileStageState::not_applicable:return "Не требуется";case ProfileStageState::unmeasured:return "Не измерено";}return "Не измерено";}
std::string profile_http_stage_label(const ProfileStageReceipt& stage){if(stage.target_http.state!=ProfileStageState::confirmed||stage.observed_http<100||stage.observed_http>599)return profile_stage_label(stage.target_http);std::string result="HTTP "+std::to_string(stage.observed_http);if(stage.expected_http>=100&&stage.expected_http<=599&&stage.expected_http!=stage.observed_http)result+=" (ожидался "+std::to_string(stage.expected_http)+")";if(stage.target_http.ms)result+=" · "+std::to_string(*stage.target_http.ms)+" мс";return result;}
bool profile_scan_same_criteria(const std::string& old_target,int old_code,const std::string& new_target,int new_code) noexcept{return !old_target.empty()&&old_target==new_target&&old_code==new_code;}
ProfileServiceReceipt summarize_service_receipt(const std::vector<ProfileHealth>& targets,unsigned target_count,const std::vector<ProfileHealth>& controls,unsigned control_count,bool cancelled){
    ProfileServiceReceipt result;result.targets=target_count;result.control_targets=control_count;
    result.observed=static_cast<unsigned>(targets.size());
    auto append=[&](const std::string& code){if(!result.http_codes.empty())result.http_codes+="/";result.http_codes+=code;};
    for(const auto& sample:targets){const auto& stage=sample.stages;if(stage.local_gateway&&stage.peer_tcp.state==ProfileStageState::confirmed)++result.local_tcp;
        if(stage.target_secure&&stage.target_tls.state==ProfileStageState::confirmed)++result.tls;
        append(stage.target_http.state==ProfileStageState::confirmed&&stage.observed_http>=100&&stage.observed_http<=599?std::to_string(stage.observed_http):"—");
        if(sample.state==ProfileHealthState::reachable)++result.reachable;}
    for(const auto& sample:controls)if(sample.state==ProfileHealthState::reachable)++result.control_ok;
    result.complete=!cancelled&&targets.size()==target_count&&controls.size()==control_count&&target_count&&control_count&&std::none_of(targets.begin(),targets.end(),[](const auto& h){return h.state==ProfileHealthState::cancelled;})&&std::none_of(controls.begin(),controls.end(),[](const auto& h){return h.state==ProfileHealthState::cancelled;});
    result.passed=result.complete&&result.reachable==target_count&&result.control_ok==control_count;
    return result;
}
bool service_receipt_current(bool owned_binding_valid,const std::string& measured_network,const std::string& current_network,std::uint64_t measured_route,std::uint64_t current_route) noexcept{return owned_binding_valid&&!measured_network.empty()&&measured_network==current_network&&measured_route==current_route;}
namespace {
// curl connect time measures only the exact peer (local SOCKS or classic proxy), never remote target TCP.
void observe_profile_stages(ProfileHealth& result,CURL* request,CURLcode code,bool peer_verified,bool exact_attempt,bool target_secure,bool tls_attributable,bool trustworthy){
    if(!trustworthy)return;auto& stages=result.stages;curl_off_t connect=0,first=0;long status=0;curl_easy_getinfo(request,CURLINFO_CONNECT_TIME_T,&connect);curl_easy_getinfo(request,CURLINFO_STARTTRANSFER_TIME_T,&first);curl_easy_getinfo(request,CURLINFO_RESPONSE_CODE,&status);
    if(peer_verified&&(connect>0||code==CURLE_OK)){stages.peer_tcp={ProfileStageState::confirmed,connect>=0?std::optional<long long>(connect/1000):std::nullopt};}
    else if(exact_attempt&&code==CURLE_COULDNT_CONNECT){stages.peer_tcp.state=ProfileStageState::failed;}
    if(!peer_verified)return;
    if(code==CURLE_OK&&status>=100&&status<=599){stages.peer_tcp.state=ProfileStageState::confirmed;if(target_secure)stages.target_tls.state=ProfileStageState::confirmed;stages.target_http={ProfileStageState::confirmed,first>0?std::optional<long long>(first/1000):std::nullopt};stages.observed_http=static_cast<int>(status);}
    else if(target_secure&&tls_attributable&&stages.peer_tcp.state==ProfileStageState::confirmed&&(code==CURLE_PEER_FAILED_VERIFICATION||code==CURLE_SSL_CONNECT_ERROR)){stages.target_tls.state=ProfileStageState::failed;}
}
struct ControlStatus {int code=0;bool dns_error=false;bool cancelled=false;RouteControlDetail detail;};
ControlStatus direct_control(const Url& target,std::stop_token stop,const std::string& pinned_peer={}){
    ControlStatus result;
    try{
        if(stop.stop_requested())throw Cancelled{};
        if(!target.secure()||curl_runtime().result!=CURLE_OK)throw std::runtime_error("Control transport unavailable");
        Easy request;if(!request.h)throw std::runtime_error("Control request unavailable");
        RequestContext context{stop};const auto url=target.string();struct Resolve{curl_slist* p=nullptr;~Resolve(){if(p)curl_slist_free_all(p);}} resolve;
        if(!pinned_peer.empty()){if(!public_source_ipv4(pinned_peer)&&!public_source_ipv6(pinned_peer))throw std::runtime_error("Invalid observed public control peer");auto address=pinned_peer.find(':')==std::string::npos?pinned_peer:"["+pinned_peer+"]";auto record=target.host+":"+std::to_string(target.port)+":"+address;resolve.p=curl_slist_append(nullptr,record.c_str());if(!resolve.p)throw std::runtime_error("Pinned control peer unavailable");set(request.h,CURLOPT_RESOLVE,resolve.p);}
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_PROXY,"");set(request.h,CURLOPT_NOPROXY,"*");
        set(request.h,CURLOPT_PROTOCOLS_STR,"https");set(request.h,CURLOPT_FOLLOWLOCATION,0L);
        set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_CONNECTTIMEOUT_MS,pinned_peer.empty()?3500L:2000L);set(request.h,CURLOPT_TIMEOUT_MS,pinned_peer.empty()?5000L:2500L);set(request.h,CURLOPT_NOSIGNAL,1L);
        set(request.h,CURLOPT_WRITEFUNCTION,write_body);set(request.h,CURLOPT_WRITEDATA,&context);
        set(request.h,CURLOPT_XFERINFOFUNCTION,progress);set(request.h,CURLOPT_XFERINFODATA,&context);set(request.h,CURLOPT_NOPROGRESS,0L);
        result.detail.attempted=true;auto started=std::chrono::steady_clock::now();auto code=curl_easy_perform(request.h);
        if(stop.stop_requested())throw Cancelled{};
        result.detail.elapsed_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();result.detail.curl_code=static_cast<int>(code);
        curl_off_t dns=0,tcp=0,tls=0;curl_easy_getinfo(request.h,CURLINFO_NAMELOOKUP_TIME_T,&dns);curl_easy_getinfo(request.h,CURLINFO_CONNECT_TIME_T,&tcp);curl_easy_getinfo(request.h,CURLINFO_APPCONNECT_TIME_T,&tls);char* peer=nullptr;
        if(curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&peer)==CURLE_OK&&peer&&(public_source_ipv4(peer)||public_source_ipv6(peer)))result.detail.peer=peer;
        result.detail.dns=pinned_peer.empty()&&(dns>0||tcp>0||tls>0);result.detail.tcp=tcp>0||tls>0;result.detail.tls=tls>0;
        result.dns_error=code==CURLE_COULDNT_RESOLVE_HOST;if(result.dns_error)result.detail.dns=false;
        if(code==CURLE_OK&&!context.overflow&&(pinned_peer.empty()||result.detail.peer==pinned_peer)){long status=0;if(curl_easy_getinfo(request.h,CURLINFO_RESPONSE_CODE,&status)==CURLE_OK&&status>=100&&status<=599){result.code=static_cast<int>(status);result.detail.tcp=true;result.detail.tls=true;result.detail.dns=pinned_peer.empty();}}
    }catch(const Cancelled&){result.cancelled=true;}
    catch(...){result.cancelled=stop.stop_requested();}
    return result;
}
ScanControl controls(const Url& first,const Url& second,std::stop_token stop){
    auto a=direct_control(first,stop),b=direct_control(second,stop);
    return {a.code,b.code,a.dns_error||b.dns_error,a.cancelled||b.cancelled||stop.stop_requested()};
}
bool controls_ok(const ScanControl& c){return !c.cancelled&&c.first==204&&c.second==204;}
}
ScanControl probe_scan_controls(std::stop_token stop){
    return controls(Url::parse("https://www.gstatic.com/generate_204"),Url::parse("https://cp.cloudflare.com/generate_204"),stop);
}
ScanControl probe_scan_controls_fixture(const Url& first,const Url& second,std::stop_token stop){
    if(first.host!="127.0.0.1"||second.host!="127.0.0.1"||!first.secure()||!second.secure())return {};
    return controls(first,second,stop);
}
namespace {
bool route_http_ok(int code){return code>=200&&code<400;}
RouteConnectivity route_connectivity(const std::array<Url,3>& targets,unsigned mask,std::stop_token stop,const RouteConnectivity* pinned=nullptr){
    RouteConnectivity result;
    std::array<std::future<ControlStatus>,3> work;
    for(unsigned i=0;i<3;++i)if(mask&(1u<<i)){if(pinned&&(!route_http_ok(pinned->code[i])||pinned->detail[i].peer.empty()))continue;work[i]=std::async(std::launch::async,[&,i]{return direct_control(targets[i],stop,pinned?pinned->detail[i].peer:std::string{});});}
    for(unsigned i=0;i<3;++i)if(work[i].valid()){auto row=work[i].get();if(!row.cancelled){result.code[i]=row.code;result.detail[i]=std::move(row.detail);}}
    if(stop.stop_requested())return {};
    return result;
}
}
const std::array<std::string,3>& route_control_hosts(){
    static const std::array<std::string,3> hosts={"www.gstatic.com","cp.cloudflare.com","www.microsoft.com"};
    return hosts;
}
RouteConnectivity probe_route_connectivity(unsigned mask,std::stop_token stop){
    return route_connectivity({Url::parse("https://www.gstatic.com/generate_204"),Url::parse("https://cp.cloudflare.com/generate_204"),Url::parse("https://www.microsoft.com/robots.txt")},mask,stop);
}
RouteConnectivity probe_route_connectivity_pinned(const RouteConnectivity& before,unsigned mask,std::stop_token stop){
    return route_connectivity({Url::parse("https://www.gstatic.com/generate_204"),Url::parse("https://cp.cloudflare.com/generate_204"),Url::parse("https://www.microsoft.com/robots.txt")},mask,stop,&before);
}
std::string route_connectivity_detail(const RouteConnectivity& value){
    std::string out;
    for(std::size_t i=0;i<value.code.size();++i){if(i)out+=" / ";const auto& detail=value.detail[i];if(!detail.attempted){out+="—";continue;}
        out+=std::to_string(value.code[i])+" [curl "+std::to_string(detail.curl_code)+", D"+(detail.dns?"1":"0")+" T"+(detail.tcp?"1":"0")+" S"+(detail.tls?"1":"0")+", "+std::to_string(detail.elapsed_ms)+"ms]";
    }return out;
}
RouteConnectivity probe_route_connectivity_fixture(const std::array<Url,3>& targets,unsigned mask,std::stop_token stop){
    for(const auto& url:targets)if(!url.secure()||url.host!="127.0.0.1")return {};
    return route_connectivity(targets,mask,stop);
}
bool route_connectivity_healthy(const RouteConnectivity& value)noexcept{
    return std::any_of(value.code.begin(),value.code.end(),route_http_ok);
}
bool route_connectivity_retained(const RouteConnectivity& before,const RouteConnectivity& after)noexcept{
    for(unsigned i=0;i<3;++i)if(route_http_ok(before.code[i])&&route_http_ok(after.code[i]))return true;
    return false;
}
std::string scan_control_label(const ScanControl& c){
    if(c.cancelled)return "Контроль отменён";
    if(controls_ok(c))return "Контроль: оба HTTPS 204";
    if(c.first==429||c.second==429)return "Контроль: HTTP 429, ограничение частоты";
    if(c.dns_error)return "Контроль: ошибка DNS";
    if(c.first||c.second)return "Контроль: HTTP "+std::to_string(c.first)+"/"+std::to_string(c.second)+" вместо 204 (0 — нет ответа)";
    return "Контроль: DNS/маршрут/TLS не подтверждены";
}
ScanFailureGuard::ScanFailureGuard(std::function<ScanControl()> probe,std::size_t threshold):probe_(std::move(probe)),threshold_(std::max<std::size_t>(1,threshold)){}
void ScanFailureGuard::refresh(){
    try{control_=probe_();}catch(...){control_={};}
    checked_=true;checked_at_=std::chrono::steady_clock::now();
}
void ScanFailureGuard::prepare(){std::lock_guard lock(mutex_);if(!checked_)refresh();}
ProfileHealth ScanFailureGuard::filter(ProfileHealth result){
    std::lock_guard lock(mutex_);
    if(result.state==ProfileHealthState::cancelled)return result;
    if(result.state==ProfileHealthState::reachable){streak_=0;threshold_checked_=false;return result;}
    if(result.state!=ProfileHealthState::unavailable&&result.state!=ProfileHealthState::unexpected_http)return result;
    ++streak_;
    if(!checked_||std::chrono::steady_clock::now()-checked_at_>=std::chrono::seconds(60)||(streak_>=threshold_&&!threshold_checked_)){
        refresh();if(streak_>=threshold_)threshold_checked_=true;
    }
    if(!controls_ok(control_)||result.http_code==429){
        result.state=ProfileHealthState::inconclusive;
        result.detail="Неопределённо: "+(result.http_code==429?std::string("цель ответила HTTP 429"):scan_control_label(control_))+" · "+result.detail;
    }
    return result;
}
std::string ScanFailureGuard::summary(){std::lock_guard lock(mutex_);return scan_control_label(control_);}
// Complete bounded media framing, MIME, and nonempty response, not merely HTTP.
bool dpi_jpeg_payload(const RequestContext& c)noexcept{
    const auto& b=c.body;auto u=[&](std::size_t n){return static_cast<unsigned char>(b[n]);};
    if(b.size()<16||u(0)!=0xff||u(1)!=0xd8||c.payload_tail_size<2||c.payload_tail[c.payload_tail_size-2]!=0xff||c.payload_tail[c.payload_tail_size-1]!=0xd9)return false;
    bool frame=false;std::size_t pos=2;
    while(pos+1<b.size()){
        if(u(pos++)!=0xff)return false;while(pos<b.size()&&u(pos)==0xff)++pos;if(pos>=b.size())return false;const auto marker=u(pos++);
        if(marker==0||marker==0xd8||marker==0xd9||(marker>=0xd0&&marker<=0xd7))return false;if(marker==1)continue;
        if(pos+2>b.size())return false;const auto length=std::size_t(u(pos))*256+u(pos+1);if(length<2||length>b.size()-pos)return false;
        const bool sof=marker>=0xc0&&marker<=0xcf&&marker!=0xc4&&marker!=0xc8&&marker!=0xcc;
        if(sof){if(length<8||(!u(pos+3)&&!u(pos+4))||(!u(pos+5)&&!u(pos+6)))return false;frame=true;}
        if(marker==0xda)return frame&&length>=6&&c.observed_bytes>pos+length+2;pos+=length;
    }return false;
}
bool dpi_png_payload(const RequestContext& c)noexcept{
    const auto& b=c.body;if(b.size()<24||b.compare(0,8,"\x89PNG\r\n\x1a\n",8)!=0||b.compare(8,8,"\0\0\0\x0dIHDR",8)!=0)return false;
    auto nonzero=[&](std::size_t offset){return b[offset]||b[offset+1]||b[offset+2]||b[offset+3];};constexpr unsigned char ending[]={0,0,0,0,'I','E','N','D',0xae,0x42,0x60,0x82};
    return nonzero(16)&&nonzero(20)&&c.payload_tail_size==12&&std::equal(ending,ending+12,c.payload_tail.begin());
}
static ProfileHealth probe_gateway_impl(const GatewayProbeBinding& binding,const Url& target,int expected_status,const std::string& marker,std::stop_token stop,bool head,long dpi_budget=0,const DpiTargetRule* dpi_rule=nullptr){
    ProfileHealth result;result.stages.local_gateway=true;result.stages.target_host=target.host;result.stages.target_secure=target.secure();result.stages.expected_http=expected_status;if(!target.secure())result.stages.target_tls.state=ProfileStageState::not_applicable;
    try{
        if((!head&&(expected_status<100||expected_status>599))||(head&&!target.secure())||marker.size()>256||target.host.size()>253)throw std::invalid_argument("Недопустимый критерий проверки");
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};};check();
        if(curl_runtime().result!=CURLE_OK)throw std::runtime_error("Не удалось инициализировать проверочный HTTP клиент");
        if(!binding.valid())throw std::runtime_error("Собственный локальный SOCKS5 не подтверждён");
        RequestContext context{stop,binding.port()};context.binding=&binding;context.bounded_prefix=dpi_rule&&dpi_rule->payload!=DpiPayloadKind::none;if(context.bounded_prefix)context.expected_marker=marker;Easy request;if(!request.h)throw std::runtime_error("Создание проверочного запроса");
        const auto proxy="socks5h://127.0.0.1:"+std::to_string(binding.port()),url=target.string();
        Secret user{binding.user()},pass{binding.password()};
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_PROXY,proxy.c_str());set(request.h,CURLOPT_PROXYTYPE,static_cast<long>(CURLPROXY_SOCKS5_HOSTNAME));
        set(request.h,CURLOPT_NOPROXY,"");
        if(binding.requires_authentication()){
            set(request.h,CURLOPT_PROXYUSERNAME,user.s.c_str());set(request.h,CURLOPT_PROXYPASSWORD,pass.s.c_str());
            set(request.h,CURLOPT_SOCKS5_AUTH,static_cast<long>(CURLAUTH_BASIC));
        }
        // Native ByeDPI binding has no credentials and explicitly uses the
        // default SOCKS5 no-auth handshake, not Xray or a system proxy.
        set(request.h,CURLOPT_OPENSOCKETFUNCTION,open_socket);set(request.h,CURLOPT_OPENSOCKETDATA,&context);
        set(request.h,CURLOPT_PROTOCOLS_STR,"http,https");set(request.h,CURLOPT_FOLLOWLOCATION,0L);set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_CONNECTTIMEOUT_MS,dpi_budget?3500L:head?18000L:4000L);set(request.h,CURLOPT_TIMEOUT_MS,dpi_budget?dpi_budget:head?26000L:9000L);set(request.h,CURLOPT_NOSIGNAL,1L);
        if(head)set(request.h,CURLOPT_NOBODY,1L);if(context.bounded_prefix)set(request.h,CURLOPT_ACCEPT_ENCODING,"");
        set(request.h,CURLOPT_WRITEFUNCTION,write_body);set(request.h,CURLOPT_WRITEDATA,&context);
        set(request.h,CURLOPT_XFERINFOFUNCTION,progress);set(request.h,CURLOPT_XFERINFODATA,&context);set(request.h,CURLOPT_NOPROGRESS,0L);
        check();if(!binding.valid())throw std::runtime_error("Проверочный шлюз остановился");
        const auto start=std::chrono::steady_clock::now();const auto code=curl_easy_perform(request.h);check();
        long status=0;curl_easy_getinfo(request.h,CURLINFO_RESPONSE_CODE,&status);result.http_code=static_cast<int>(status);
        curl_off_t first_byte=0;if(curl_easy_getinfo(request.h,CURLINFO_STARTTRANSFER_TIME_T,&first_byte)==CURLE_OK&&first_byte>0)result.latency_ms=first_byte/1000;
        else result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        char* peer=nullptr;long port=0;const bool peer_verified=curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&peer)==CURLE_OK&&curl_easy_getinfo(request.h,CURLINFO_PRIMARY_PORT,&port)==CURLE_OK&&peer&&std::string(peer)=="127.0.0.1"&&port==binding.port();
        observe_profile_stages(result,request.h,code,peer_verified,context.attempted_socket,target.secure(),true,!context.blocked_socket&&!context.overflow&&binding.valid());
        if(context.blocked_socket)throw std::runtime_error("Попытка соединения не через собственный шлюз заблокирована");
        if(context.overflow)throw std::runtime_error("Ответ превышает лимит проверки");
        if(code!=CURLE_OK)throw std::runtime_error(std::string("Проверка через сервер: ")+curl_easy_strerror(code));
        if(!peer_verified)throw std::runtime_error("Ответ получен не через проверочный шлюз");
        if(!binding.valid())throw std::runtime_error("Проверочный шлюз остановился");
        if(head&&(status<100||status>599))throw std::runtime_error("HTTPS ответ не подтверждён");
        if(!head&&(context.bounded_prefix?(status<200||status>=300):status!=expected_status)){result.state=ProfileHealthState::unexpected_http;result.detail="HTTP "+std::to_string(status)+(context.bounded_prefix?" вместо подтверждённого 2xx":" вместо "+std::to_string(expected_status));return result;}
        if(context.bounded_prefix){char* raw_type=nullptr;std::string mime;if(curl_easy_getinfo(request.h,CURLINFO_CONTENT_TYPE,&raw_type)==CURLE_OK&&raw_type){mime=raw_type;for(auto& c:mime)if(c>='A'&&c<='Z')c=static_cast<char>(c+32);}auto valid_type=[&](std::string_view type){return mime==type||mime.starts_with(std::string(type)+";");};bool valid=false;switch(dpi_rule->payload){case DpiPayloadKind::html:valid=valid_type("text/html");break;case DpiPayloadKind::jpeg:valid=valid_type("image/jpeg")&&dpi_jpeg_payload(context);break;case DpiPayloadKind::png:valid=valid_type("image/png")&&dpi_png_payload(context);break;default:break;}if(!valid||context.observed_bytes<dpi_rule->minimum_bytes){result.state=ProfileHealthState::unexpected_http;result.detail="HTTP 2xx, но ожидаемый тип/объём содержимого не подтверждён";return result;}}
        if(!marker.empty()&&!(context.bounded_prefix?context.marker_seen:context.body.find(marker)!=std::string::npos)){result.state=ProfileHealthState::unexpected_http;result.detail="Маркер ответа не получен";return result;}
        check();if(!binding.valid())throw std::runtime_error("Проверочный шлюз остановился");
        result.state=ProfileHealthState::reachable;result.detail=context.bounded_prefix?"HTTPS GET · HTTP "+std::to_string(status)+" · подтверждённое содержимое "+std::to_string(context.observed_bytes)+" Б":head?"HTTPS HEAD · HTTP "+std::to_string(status)+" · "+std::to_string(result.latency_ms)+" мс":target.secure()?"HTTPS подтверждён":"HTTP подтверждён";
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=ProfileHealthState::unavailable;result.detail=e.what();}
    return result;
}

ProfileHealth probe_gateway_binding(const GatewayProbeBinding& binding,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){return probe_gateway_impl(binding,target,expected_status,marker,stop,false);}
ProfileHealth probe_gateway_https_head(const GatewayProbeBinding& binding,const Url& target,std::stop_token stop){return probe_gateway_impl(binding,target,0,{},stop,true);}
unsigned dpi_optional_transport_required(unsigned optional_count) noexcept{return optional_count/2+optional_count%2;}
bool dpi_two_rounds_confirmed(bool first,bool second,bool first_control,bool second_control,bool complete) noexcept{return first&&second&&first_control&&second_control&&complete;}
std::vector<DpiTargetRule> dpi_service_targets(const std::string& service,bool full){
    std::vector<DpiTargetRule> result;
    if(service=="YouTube")result={{"https://www.youtube.com/",200,"ytInitialData",false,DpiPayloadKind::html,512},{"https://i.ytimg.com/vi/aqz-KE-bpKQ/hqdefault.jpg",200,"",false,DpiPayloadKind::jpeg,512},{"https://youtu.be/",0,"",true},{"https://yt3.ggpht.com/",0,"",true},{"https://youtubei.googleapis.com/",0,"",true},{"https://signaler-pa.youtube.com/",0,"",true},{"https://manifest.googlevideo.com/",0,"",true},{"https://redirector.googlevideo.com/",0,"",true}};
    else if(service=="Telegram")result={{"https://telegram.org/",200,"Telegram",false,DpiPayloadKind::html,512},{"https://core.telegram.org/",200,"Telegram",false,DpiPayloadKind::html,256},{"https://t.me/",0,"",true},{"https://web.telegram.org/",0,"",true},{"https://api.telegram.org/",0,"",true}};
    else if(service=="Discord")result={{"https://discord.com/",200,"Discord",false,DpiPayloadKind::html,512},{"https://cdn.discordapp.com/embed/avatars/0.png",200,"",false,DpiPayloadKind::png,128},{"https://gateway.discord.gg/",0,"",true},{"https://media.discordapp.net/",0,"",true},{"https://status.discord.com/",0,"",true}};
    else throw std::invalid_argument("Неизвестная цель подбора DPI");
    if(!full)result.resize(2);return result;
}
std::vector<DpiTargetRule> dpi_control_targets(bool full){std::vector<DpiTargetRule> result={{"https://www.gstatic.com/generate_204",204,"",false},{"https://cp.cloudflare.com/generate_204",204,"",false}};if(!full)result.resize(1);return result;}
ProfileHealth probe_gateway_dpi_target(const GatewayProbeBinding& binding,const DpiTargetRule& rule,std::stop_token stop){
    if(rule.transport_only&&(rule.expected_http||!rule.marker.empty()||rule.payload!=DpiPayloadKind::none||rule.minimum_bytes))throw std::invalid_argument("Транспортная проверка не должна имитировать HTTP-критерий");
    if(rule.payload!=DpiPayloadKind::none&&(rule.minimum_bytes==0||rule.minimum_bytes>65536||rule.expected_http!=200||(rule.payload==DpiPayloadKind::html&&rule.marker.empty())))throw std::invalid_argument("Некорректный критерий содержимого DPI");
    return probe_gateway_impl(binding,Url::parse(rule.url),rule.expected_http,rule.marker,stop,rule.transport_only,6500L,&rule);
}
namespace {
template<class Probe>ProfileHealth try_https_targets(const Url& a,const Url& b,Probe test,std::stop_token stop){
    auto first=test(a);
    if(first.state==ProfileHealthState::reachable){first.detail+=" · Цель: "+a.host;return first;}
    if(first.state==ProfileHealthState::cancelled||stop.stop_requested())return {ProfileHealthState::cancelled,0,0,"Отменено"};
    if(first.http_code==407){first.detail+=" · Аутентификация прокси не подтверждена";return first;}
    auto second=test(b);
    if(second.state==ProfileHealthState::reachable){second.detail+=" · Резервная цель: "+b.host;return second;}
    if(second.state==ProfileHealthState::cancelled||stop.stop_requested())return {ProfileHealthState::cancelled,0,0,"Отменено"};
    second.detail=a.host+": "+first.detail+"; "+b.host+": "+second.detail;
    if(first.http_code==429)second.http_code=429;
    return second;
}
}
static ProfileHealth probe_profile_targets(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop,const Url* second=nullptr){
    ProfileHealth result;result.stages.local_gateway=true;result.stages.target_host=target.host;result.stages.target_secure=target.secure();result.stages.expected_http=expected_status;if(!target.secure())result.stages.target_tls.state=ProfileStageState::not_applicable;
    try{
        if(expected_status<100||expected_status>599||marker.size()>256||target.host.size()>253)throw std::invalid_argument("Недопустимый критерий проверки");
        if(stop.stop_requested())throw Cancelled{};
        NativeGateway gateway;gateway.start(exe,profile);
        while(true){if(stop.stop_requested())throw Cancelled{};auto state=gateway.poll();if(state==GatewayPhase::listening)break;if(state==GatewayPhase::error||state==GatewayPhase::off)throw std::runtime_error(gateway.error().empty()?"Проверочный шлюз остановлен":gateway.error());std::this_thread::sleep_for(std::chrono::milliseconds(50));}
        auto binding=gateway.probe_binding();if(!binding)throw std::runtime_error("Проверочный шлюз не подтверждён");
        auto test=[&](const Url& url){return probe_gateway_binding(*binding,url,expected_status,marker,stop);};
        if(second)return try_https_targets(target,*second,test,stop);
        return test(target);
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=ProfileHealthState::unavailable;result.detail=e.what();}
    return result;
}

ProfileHealth probe_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){
    return probe_profile_targets(exe,profile,target,expected_status,marker,stop);
}


namespace {
struct ExactPeerContext {
    std::stop_token stop;
    int family=AF_UNSPEC;
    std::array<unsigned char,16> bytes{};
    unsigned short port=0;
    bool denied=false,attempted=false;
    bool matches(const sockaddr* sa,int len)const{
        if(!sa||sa->sa_family!=family)return false;
        if(family==AF_INET&&len>=sizeof(sockaddr_in)){
            const auto* p=reinterpret_cast<const sockaddr_in*>(sa);
            return ntohs(p->sin_port)==port&&std::memcmp(&p->sin_addr,bytes.data(),4)==0;
        }
        if(family==AF_INET6&&len>=sizeof(sockaddr_in6)){
            const auto* p=reinterpret_cast<const sockaddr_in6*>(sa);
            return ntohs(p->sin6_port)==port&&p->sin6_scope_id==0&&std::memcmp(&p->sin6_addr,bytes.data(),16)==0;
        }
        return false;
    }
};
curl_socket_t exact_peer_socket(void* data,curlsocktype purpose,struct curl_sockaddr* address){
    auto& ctx=*static_cast<ExactPeerContext*>(data);
    if(ctx.stop.stop_requested()||purpose!=CURLSOCKTYPE_IPCXN||!address||address->socktype!=SOCK_STREAM||!ctx.matches(&address->addr,static_cast<int>(address->addrlen))){
        ctx.denied=true;return CURL_SOCKET_BAD;
    }
    ctx.attempted=true;return WSASocketW(address->family,address->socktype,address->protocol,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT);
}
int exact_peer_progress(void* data,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<ExactPeerContext*>(data)->stop.stop_requested()?1:0;}
ProfileHealth dns_https_impl(const Url& target,const std::string& address,bool fixture,std::stop_token stop){
    ProfileHealth result;
    try{
        if(stop.stop_requested())throw Cancelled{};
        if(!target.secure()||!public_source_hostname(target.host)||!target.port)throw std::invalid_argument("Требуется публичный HTTPS-домен");
        if(fixture){
            if(target.host!="contour-ci.example.com"||address!="127.0.0.1")throw std::invalid_argument("Недопустимый тестовый адрес");
        }else if(!public_source_ipv4(address)&&!public_source_ipv6(address))throw std::invalid_argument("DNS вернул непубличный адрес; HTTPS не отправлен");
        if(curl_runtime().result!=CURLE_OK)throw std::runtime_error("Не удалось инициализировать HTTPS");
        ExactPeerContext ctx;ctx.stop=stop;ctx.port=target.port;
        auto ip=wide(address);
        if(InetPtonW(AF_INET,ip.c_str(),ctx.bytes.data())==1)ctx.family=AF_INET;
        else if(InetPtonW(AF_INET6,ip.c_str(),ctx.bytes.data())==1)ctx.family=AF_INET6;
        else throw std::invalid_argument("Некорректный IP DNS");
        struct List{curl_slist* p=nullptr;~List(){if(p)curl_slist_free_all(p);}} list;
        const auto rule=target.host+":"+std::to_string(target.port)+":"+(ctx.family==AF_INET6?"["+address+"]":address);
        list.p=curl_slist_append(nullptr,rule.c_str());if(!list.p)throw std::runtime_error("Не удалось закрепить адрес DNS");
        Easy request;if(!request.h)throw std::runtime_error("Не удалось создать HTTPS запрос");
        const auto url=target.string();
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_RESOLVE,list.p);
        set(request.h,CURLOPT_PROXY,"");set(request.h,CURLOPT_NOPROXY,"*");
        set(request.h,CURLOPT_IPRESOLVE,static_cast<long>(ctx.family==AF_INET?CURL_IPRESOLVE_V4:CURL_IPRESOLVE_V6));
        set(request.h,CURLOPT_OPENSOCKETFUNCTION,exact_peer_socket);set(request.h,CURLOPT_OPENSOCKETDATA,&ctx);
        set(request.h,CURLOPT_PROTOCOLS_STR,"https");set(request.h,CURLOPT_FOLLOWLOCATION,0L);set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_NOBODY,1L);set(request.h,CURLOPT_CONNECTTIMEOUT_MS,4000L);set(request.h,CURLOPT_TIMEOUT_MS,8000L);set(request.h,CURLOPT_NOSIGNAL,1L);
        set(request.h,CURLOPT_XFERINFOFUNCTION,exact_peer_progress);set(request.h,CURLOPT_XFERINFODATA,&ctx);set(request.h,CURLOPT_NOPROGRESS,0L);
        const auto started=std::chrono::steady_clock::now();const auto code=curl_easy_perform(request.h);
        result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
        if(stop.stop_requested())throw Cancelled{};
        if(ctx.denied)throw std::runtime_error("Соединение с другим адресом заблокировано");
        if(code!=CURLE_OK)throw std::runtime_error(std::string("HTTPS: ")+curl_easy_strerror(code));
        char* peer=nullptr;long port=0,status=0;
        if(curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&peer)!=CURLE_OK||!peer||
            curl_easy_getinfo(request.h,CURLINFO_PRIMARY_PORT,&port)!=CURLE_OK||port!=target.port||
            curl_easy_getinfo(request.h,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK||status<100||status>599)throw std::runtime_error("HTTPS-ответ не подтверждён");
        std::array<unsigned char,16> actual{};
        if(InetPtonW(ctx.family,wide(peer).c_str(),actual.data())!=1||actual!=ctx.bytes)throw std::runtime_error("IP фактического ответа не совпал с DNS");
        result.http_code=static_cast<int>(status);result.state=ProfileHealthState::reachable;
        result.detail="HTTPS HEAD: HTTP "+std::to_string(status)+" · "+address+" · "+std::to_string(result.latency_ms)+" мс";
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=ProfileHealthState::unavailable;result.detail=e.what();}
    return result;
}
}
ProfileHealth probe_dns_address_https(const Url& target,const std::string& address,std::stop_token stop){return dns_https_impl(target,address,false,stop);}
ProfileHealth probe_dns_address_https_fixture(const Url& target,const std::string& address,std::stop_token stop){return dns_https_impl(target,address,true,stop);}


bool classic_proxy_protocol(const GatewayProfile& p)noexcept{
    return p.protocol=="http"||p.protocol=="https"||p.protocol=="socks4"||p.protocol=="socks4a"||p.protocol=="socks5";
}
namespace {
struct ClassicDocument{std::string body,mime;~ClassicDocument(){if(!body.empty())SecureZeroMemory(body.data(),body.size());}};
ProfileHealth probe_classic_impl(const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop,ClassicDocument* document,const std::string& echo_nonce={}){
    ProfileHealth result;result.stages.target_host=target.host;result.stages.target_secure=target.secure();result.stages.expected_http=expected_status;if(!target.secure())result.stages.target_tls.state=ProfileStageState::not_applicable;
    try{
        if(stop.stop_requested())throw Cancelled{};
        if(!classic_proxy_protocol(profile)||!profile.port||expected_status<100||expected_status>599||marker.size()>256)throw std::invalid_argument("Недопустимый классический прокси или критерий проверки");
        if(curl_runtime().result!=CURLE_OK)throw std::runtime_error("Не удалось инициализировать проверку");
        ExactPeerContext peer;peer.stop=stop;peer.port=profile.port;
        auto parse_address=[&](const std::string& value){
            peer.bytes.fill(0);const auto ip=wide(value);
            if(InetPtonW(AF_INET,ip.c_str(),peer.bytes.data())==1){peer.family=AF_INET;return true;}
            if(InetPtonW(AF_INET6,ip.c_str(),peer.bytes.data())==1){peer.family=AF_INET6;return true;}
            peer.family=AF_UNSPEC;return false;
        };
        std::string literal=profile.host;
        if(!parse_address(literal)){
            // Saved profiles can explicitly point to private/LAN proxies, whereas collected
            // public candidates have already been validated and pinned by the source scanner.
            const auto dns_started=std::chrono::steady_clock::now();const auto answers=resolve_source_host(profile.host,stop);const auto dns_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-dns_started).count();literal.clear();
            for(const auto& value:answers)if(parse_address(value)&&peer.family==AF_INET){literal=value;break;}
            if(literal.empty())for(const auto& value:answers)if(parse_address(value)){literal=value;break;}
            if(stop.stop_requested())throw Cancelled{};result.stages.proxy_dns={literal.empty()?ProfileStageState::failed:ProfileStageState::confirmed,dns_ms};if(literal.empty())throw std::runtime_error("DNS прокси не вернул адрес");
        }else result.stages.proxy_dns.state=ProfileStageState::not_applicable;
        if(stop.stop_requested())throw Cancelled{};
        std::string authority=literal;
        if(profile.protocol=="https")authority=profile.sni;
        if(authority.empty())throw std::invalid_argument("HTTPS прокси: отсутствует TLS-имя");
        auto bracket=[](const std::string& address){return address.find(':')==std::string::npos?address:"["+address+"]";};
        struct List{curl_slist* p=nullptr;~List(){if(p)curl_slist_free_all(p);}} list;
        if(authority!=literal){
            // The original HTTPS proxy SNI must remain in the URL, after source pinning.
            // curl receives a private per-request mapping, then an independent socket gate.
            if(authority.size()>253||!std::all_of(authority.begin(),authority.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.';}))throw std::invalid_argument("HTTPS прокси: некорректное TLS-имя для закреплённого IP");
            const auto rule=authority+":"+std::to_string(profile.port)+":"+bracket(literal);
            list.p=curl_slist_append(nullptr,rule.c_str());if(!list.p)throw std::runtime_error("Не удалось закрепить адрес прокси");
        }
        const auto scheme=profile.protocol=="socks5"?"socks5h":profile.protocol;
        const auto proxy=scheme+"://"+bracket(authority)+":"+std::to_string(profile.port),url=target.string();
        List headers;
        if(!echo_nonce.empty()){
            if(target.secure()||echo_nonce.size()!=32||!std::all_of(echo_nonce.begin(),echo_nonce.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))throw std::invalid_argument("Недопустимый тест заголовков");
            headers.p=curl_slist_append(nullptr,("X-Contour-Probe: "+echo_nonce).c_str());if(!headers.p)throw std::runtime_error("Не удалось создать заголовок проверки");
        }
        Easy request;if(!request.h)throw std::runtime_error("Не удалось создать запрос");
        RequestContext context{stop,0};
        Secret user{profile.user},pass{profile.password};
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_PROXY,proxy.c_str());set(request.h,CURLOPT_NOPROXY,"");
        long kind=CURLPROXY_HTTP;
        if(profile.protocol=="https")kind=CURLPROXY_HTTPS;
        else if(profile.protocol=="socks5")kind=CURLPROXY_SOCKS5_HOSTNAME;
        else if(profile.protocol=="socks4")kind=CURLPROXY_SOCKS4;
        else if(profile.protocol=="socks4a")kind=CURLPROXY_SOCKS4A;
        set(request.h,CURLOPT_PROXYTYPE,kind);
        if(headers.p){set(request.h,CURLOPT_HTTPHEADER,headers.p);set(request.h,CURLOPT_HEADEROPT,static_cast<long>(CURLHEADER_SEPARATE));}
        if(list.p)set(request.h,CURLOPT_RESOLVE,list.p);
        if(profile.protocol=="http"||profile.protocol=="https"){
            set(request.h,CURLOPT_HTTPPROXYTUNNEL,echo_nonce.empty()?1L:0L);
            if(!user.s.empty())set(request.h,CURLOPT_PROXYAUTH,static_cast<long>(CURLAUTH_BASIC));
        }else if(profile.protocol=="socks5"&&!user.s.empty())set(request.h,CURLOPT_SOCKS5_AUTH,static_cast<long>(CURLAUTH_BASIC));
        if(!user.s.empty()){set(request.h,CURLOPT_PROXYUSERNAME,user.s.c_str());set(request.h,CURLOPT_PROXYPASSWORD,pass.s.c_str());}
        set(request.h,CURLOPT_OPENSOCKETFUNCTION,exact_peer_socket);set(request.h,CURLOPT_OPENSOCKETDATA,&peer);
        set(request.h,CURLOPT_PROTOCOLS_STR,"http,https");set(request.h,CURLOPT_FOLLOWLOCATION,0L);set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_PROXY_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_PROXY_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_CONNECTTIMEOUT_MS,5000L);set(request.h,CURLOPT_TIMEOUT_MS,9000L);set(request.h,CURLOPT_NOSIGNAL,1L);
        set(request.h,CURLOPT_WRITEFUNCTION,write_body);set(request.h,CURLOPT_WRITEDATA,&context);
        set(request.h,CURLOPT_XFERINFOFUNCTION,progress);set(request.h,CURLOPT_XFERINFODATA,&context);set(request.h,CURLOPT_NOPROGRESS,0L);
        const auto started=std::chrono::steady_clock::now();const auto code=curl_easy_perform(request.h);
        if(stop.stop_requested())throw Cancelled{};
        long status=0;curl_easy_getinfo(request.h,CURLINFO_RESPONSE_CODE,&status);
        result.http_code=static_cast<int>(status);
        curl_off_t first=0;if(curl_easy_getinfo(request.h,CURLINFO_STARTTRANSFER_TIME_T,&first)==CURLE_OK&&first>0)result.latency_ms=first/1000;
        else result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
        char* actual_ip=nullptr;long actual_port=0,connect_status=0;std::array<unsigned char,16> actual{};
        const bool peer_verified=curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&actual_ip)==CURLE_OK&&actual_ip&&curl_easy_getinfo(request.h,CURLINFO_PRIMARY_PORT,&actual_port)==CURLE_OK&&actual_port==profile.port&&InetPtonW(peer.family,wide(actual_ip).c_str(),actual.data())==1&&actual==peer.bytes;
        curl_easy_getinfo(request.h,CURLINFO_HTTP_CONNECTCODE,&connect_status);const bool tls_attributable=profile.protocol!="http"&&profile.protocol!="https"||connect_status==200;
        observe_profile_stages(result,request.h,code,peer_verified,peer.attempted,target.secure(),tls_attributable,!peer.denied&&!context.overflow&&echo_nonce.empty());
        if(peer.denied)throw std::runtime_error("Попытка соединения не с закреплённым прокси заблокирована");
        if(context.overflow)throw std::runtime_error("Ответ превышает лимит проверки");
        if(code!=CURLE_OK)throw std::runtime_error(std::string("Нативный прокси: ")+curl_easy_strerror(code));
        if(!peer_verified)throw std::runtime_error("Ответ получен не через выбранный прокси");
        if(status!=expected_status){result.state=ProfileHealthState::unexpected_http;result.detail="HTTP "+std::to_string(status)+" вместо "+std::to_string(expected_status);return result;}
        if(!marker.empty()&&context.body.find(marker)==std::string::npos){result.state=ProfileHealthState::unexpected_http;result.detail="Маркер ответа не получен";return result;}
        if(document){
            char* mime=nullptr;if(curl_easy_getinfo(request.h,CURLINFO_CONTENT_TYPE,&mime)!=CURLE_OK||!mime)throw std::runtime_error("Ответ JSON без Content-Type");
            document->mime=mime;document->body=std::move(context.body);
        }
        result.state=ProfileHealthState::reachable;result.detail="Нативный "+profile.protocol+" · "+(target.secure()?"HTTPS подтверждён":"HTTP подтверждён");
    }catch(const Cancelled&){result.state=ProfileHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=stop.stop_requested()?ProfileHealthState::cancelled:ProfileHealthState::unavailable;result.detail=stop.stop_requested()?"Отменено":e.what();}
    return result;
}


Json classic_json(const ClassicDocument& document){
    auto mime=trim(document.mime);std::transform(mime.begin(),mime.end(),mime.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    const auto semi=mime.find(';');if(semi!=std::string::npos)mime=trim(mime.substr(0,semi));
    if(mime!="application/json"||document.body.empty()||document.body.size()>16*1024)throw std::runtime_error("Недопустимый JSON ответа");
    std::size_t nodes=0;
    return Json::parse(document.body,[&](int depth,Json::parse_event_t,const Json&){if(depth>12||++nodes>256)throw std::runtime_error("Лимит JSON");return true;});
}
std::string canonical_public_ip(const std::string& raw){
    if(raw.empty()||raw.size()>64)return {};
    try{
        auto parsed=parse_lookup_target(raw);if(parsed.kind!=LookupKind::ipv4&&parsed.kind!=LookupKind::ipv6)return {};
        if(!public_source_ipv4(parsed.canonical)&&!public_source_ipv6(parsed.canonical))return {};
        return parsed.canonical;
    }catch(...){return {};}
}
ProxyExitObservation parse_exit_document(const Json& j){
    ProxyExitObservation result;
    if(!j.is_object()||!j.contains("ip")||!j.at("ip").is_string())throw std::runtime_error("Нет IP в ответе");
    result.ip=canonical_public_ip(j.at("ip").get<std::string>());if(result.ip.empty())throw std::runtime_error("Сервис не вернул публичный IP");
    if(j.contains("country")&&j.at("country").is_string()){
        auto c=j.at("country").get<std::string>();
        std::transform(c.begin(),c.end(),c.begin(),[](unsigned char ch){return static_cast<char>(std::toupper(ch));});
        if(c.size()==2&&std::all_of(c.begin(),c.end(),[](char ch){return ch>='A'&&ch<='Z';}))result.country=c;
    }
    result.detail="Наблюдаемый выход: "+result.ip+(result.country.empty()?" · Страна неизвестна":" · "+result.country);
    return result;
}
ProxyExitObservation exit_document(const GatewayProfile& profile,const Url& endpoint,std::stop_token stop){
    ProxyExitObservation result;
    if(!endpoint.secure()){result.detail="Требуется HTTPS";return result;}
    ClassicDocument document;auto health=probe_classic_impl(profile,endpoint,200,{},stop,&document);
    if(health.state!=ProfileHealthState::reachable){result.detail=health.detail;return result;}
    try{return parse_exit_document(classic_json(document));}catch(const std::exception& e){result.detail=e.what();return result;}
}
std::string reference_document(const Url& endpoint,std::stop_token stop){
    try{auto response=lookup_document(endpoint,16*1024,stop);if(response.status==200)return parse_exit_document(response.body).ip;}catch(...){}
    return {};
}
std::string new_echo_nonce(){
    std::array<unsigned char,16> bytes{};
    if(BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("Недоступен генератор случайных чисел");
    constexpr char hex[]="0123456789abcdef";std::string out;out.reserve(32);
    for(auto byte:bytes){out.push_back(hex[byte>>4]);out.push_back(hex[byte&15]);}
    return out;
}
bool contains_reference(const std::string& text,const std::string& reference){
    auto token=[](unsigned char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')||c=='.'||c==':';};
    for(std::size_t i=0;i<text.size();){
        while(i<text.size()&&!token(static_cast<unsigned char>(text[i])))++i;
        const auto start=i;while(i<text.size()&&token(static_cast<unsigned char>(text[i])))++i;
        if(i==start)continue;auto raw=text.substr(start,i-start);if(raw.size()>64)continue;
        if(canonical_public_ip(raw)==reference)return true;
        if(raw.find('.')!=std::string::npos&&std::count(raw.begin(),raw.end(),':')==1&&canonical_public_ip(raw.substr(0,raw.find(':')))==reference)return true;
        std::transform(raw.begin(),raw.end(),raw.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(raw.starts_with("::ffff:")&&canonical_public_ip(raw.substr(7))==reference)return true;
    }return false;
}
ProxyExitObservation classify_identity(const GatewayProfile& profile,ProxyExitObservation result,const Url& headers,const std::string& raw_reference,std::stop_token stop){
    if(result.ip.empty()||stop.stop_requested())return result;
    auto reference=canonical_public_ip(raw_reference);
    if(reference.empty()){result.detail+=" · Анонимность не проверена: нет IP текущей сети";return result;}
    if(reference==result.ip){
        result.anonymity=ProxyAnonymity::transparent;result.detail+=" · Transparent (IP совпадает с текущей сетью)";return result;
    }
    try{
        auto nonce=new_echo_nonce();ClassicDocument document;
        auto health=probe_classic_impl(profile,headers,200,{},stop,&document,nonce);
        if(health.state!=ProfileHealthState::reachable)throw std::runtime_error("нет подтверждённого ответа заголовков");
        auto j=classic_json(document);if(!j.is_object()||!j.contains("headers")||!j.at("headers").is_object()||j.at("headers").size()>64)throw std::runtime_error("нет набора HTTP-заголовков");
        std::map<std::string,std::string> values;
        struct Wipe{std::map<std::string,std::string>& values;~Wipe(){for(auto& [key,value]:values)if(!value.empty())SecureZeroMemory(value.data(),value.size());}} wipe{values};
        for(auto it=j.at("headers").begin();it!=j.at("headers").end();++it){
            auto key=it.key();if(key.empty()||key.size()>100||!it.value().is_string()||it.value().get_ref<const std::string&>().size()>2048)throw std::runtime_error("некорректный набор заголовков");
            std::transform(key.begin(),key.end(),key.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
            if(!values.emplace(key,it.value().get<std::string>()).second)throw std::runtime_error("дубли заголовков");
        }
        if(!values.contains("host")||!values.contains("x-contour-probe")||values["x-contour-probe"]!=nonce)throw std::runtime_error("нет точного эха одноразового маркера");
        constexpr std::string_view indicators[]={"forwarded","via","x-forwarded-for","x-forwarded-host","x-forwarded-proto","x-real-ip","client-ip","x-client-ip","true-client-ip","proxy-connection","proxy-agent","x-proxy-id","x-bluecoat-via","cf-connecting-ip"};
        bool marked=false,leaked=false;
        for(auto field:indicators){auto it=values.find(std::string(field));if(it!=values.end()){marked=true;if(contains_reference(it->second,reference))leaked=true;}}
        if(leaked){result.anonymity=ProxyAnonymity::transparent;result.detail+=" · Transparent (IP текущей сети в заголовке)";}
        else if((reference.find(':')==std::string::npos)!=(result.ip.find(':')==std::string::npos))result.detail+=" · Анонимность неизвестна: разные семейства IP";
        else if(marked){result.anonymity=ProxyAnonymity::anonymous;result.detail+=" · Anonymous (признаки прокси, IP текущей сети не найден)";}
        else{result.anonymity=ProxyAnonymity::elite;result.detail+=" · Elite (по одному тесту, не гарантия)";}
    }catch(const std::exception&){result.detail+=" · Анонимность неизвестна: ответ заголовков не подтверждён";}
    return result;
}
}
ProfileHealth probe_classic_proxy(const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){
    return probe_classic_impl(profile,target,expected_status,marker,stop,nullptr);
}
ProxyExitObservation observe_classic_exit(const GatewayProfile& profile,std::stop_token stop){
    auto first=exit_document(profile,Url::parse("https://api.country.is/"),stop);
    if(!first.ip.empty()||stop.stop_requested())return first;
    auto fallback=exit_document(profile,Url::parse("https://api.ipify.org/?format=json"),stop);
    return fallback;
}
ProxyExitObservation observe_classic_exit_fixture(const GatewayProfile& profile,const Url& owned,std::stop_token stop){
    if(owned.host!="contour-ci.example.com"||profile.host!="127.0.0.1"||!owned.secure())return {"","","Недопустимый адрес теста"};
    return exit_document(profile,owned,stop);
}

std::string proxy_anonymity_label(ProxyAnonymity value){
    switch(value){case ProxyAnonymity::transparent:return "Transparent";case ProxyAnonymity::anonymous:return "Anonymous";case ProxyAnonymity::elite:return "Elite (тест)";default:return "Неизвестно";}
}
std::string observe_current_reference_ip(std::stop_token stop){
    auto first=reference_document(Url::parse("https://api.country.is/"),stop);
    if(!first.empty()||stop.stop_requested())return first;
    return reference_document(Url::parse("https://api.ipify.org/?format=json"),stop);
}
ProxyExitObservation observe_classic_identity(const GatewayProfile& profile,const std::string& reference,std::stop_token stop){
    auto base=observe_classic_exit(profile,stop);
    auto observed=classify_identity(profile,base,Url::parse("http://httpbin.org/headers"),reference,stop);
    if(observed.anonymity!=ProxyAnonymity::unknown||base.ip.empty()||reference.empty()||stop.stop_requested())return observed;
    return classify_identity(profile,std::move(base),Url::parse("http://postman-echo.com/headers"),reference,stop);
}
std::string observe_reference_ip_fixture(const Url& owned,std::stop_token stop){
    if(!owned.secure()||owned.host!="127.0.0.1")return {};
    return reference_document(owned,stop);
}
ProxyExitObservation observe_classic_identity_fixture(const GatewayProfile& profile,const Url& owned_exit,const Url& owned_headers,const std::string& reference,std::stop_token stop){
    if(profile.host!="127.0.0.1"||!owned_exit.secure()||owned_exit.host!="contour-ci.example.com"||owned_headers.secure()||owned_headers.host!="contour-ci.example.com")return {"","","Недопустимый адрес теста"};
    return classify_identity(profile,exit_document(profile,owned_exit,stop),owned_headers,reference,stop);
}
// A separate easy handle per TCP stream. libcurl establishes verified TLS to
// the pinned HTTPS proxy, authenticates CONNECT, then exposes encrypted I/O;
// the downstream application's actual TLS to its destination stays opaque.
bool relay_https_connect_proxy(const GatewayProfile& profile,const std::string& target_host,unsigned short target_port,std::uintptr_t local_socket,const std::function<bool()>& on_connected,const std::function<bool()>& alive,std::stop_token stop){
    bool established=false;
    try{
        if(profile.protocol!="https"||!profile.port||!target_port||target_host.empty()||stop.stop_requested()||!alive()||curl_runtime().result!=CURLE_OK)return false;
        ExactPeerContext peer;peer.stop=stop;peer.port=profile.port;
        auto parse=[&](const std::string& literal){
            peer.bytes.fill(0);auto ip=wide(literal);
            if(InetPtonW(AF_INET,ip.c_str(),peer.bytes.data())==1){peer.family=AF_INET;return true;}
            if(InetPtonW(AF_INET6,ip.c_str(),peer.bytes.data())==1){peer.family=AF_INET6;return true;}
            peer.family=AF_UNSPEC;return false;
        };
        std::string literal=profile.host;
        if(!parse(literal)){
            auto values=resolve_source_host(profile.host,stop);literal.clear();
            for(auto& value:values)if(parse(value)){literal=value;break;}
            if(literal.empty())return false;
        }
        auto bracket=[](const std::string& value){return value.find(':')==std::string::npos?value:"["+value+"]";};
        auto authority=profile.sni;if(authority.empty())return false;
        struct List{curl_slist* p=nullptr;~List(){if(p)curl_slist_free_all(p);}} resolve;
        if(authority!=literal){
            if(authority.size()>253||!std::all_of(authority.begin(),authority.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.';}))return false;
            const auto rule=authority+":"+std::to_string(profile.port)+":"+bracket(literal);
            resolve.p=curl_slist_append(nullptr,rule.c_str());if(!resolve.p)return false;
        }
        // The target URL is HTTP solely to establish raw CONNECT. No HTTP
        // request is made to target here; the client's bytes are relayed after.
        if(!public_source_hostname(target_host)){
            IN_ADDR v4{};IN6_ADDR v6{};
            if(InetPtonW(AF_INET,wide(target_host).c_str(),&v4)!=1&&InetPtonW(AF_INET6,wide(target_host).c_str(),&v6)!=1)return false;
        }
        auto url="http://"+bracket(target_host)+":"+std::to_string(target_port)+"/";
        auto proxy="https://"+bracket(authority)+":"+std::to_string(profile.port);
        Secret user{profile.user},pass{profile.password};Easy request;if(!request.h)return false;
        set(request.h,CURLOPT_URL,url.c_str());set(request.h,CURLOPT_PROXY,proxy.c_str());set(request.h,CURLOPT_PROXYTYPE,static_cast<long>(CURLPROXY_HTTPS));
        set(request.h,CURLOPT_NOPROXY,"");set(request.h,CURLOPT_HTTPPROXYTUNNEL,1L);set(request.h,CURLOPT_CONNECT_ONLY,1L);
        if(resolve.p)set(request.h,CURLOPT_RESOLVE,resolve.p);
        if(!user.s.empty()){set(request.h,CURLOPT_PROXYAUTH,static_cast<long>(CURLAUTH_BASIC));set(request.h,CURLOPT_PROXYUSERNAME,user.s.c_str());set(request.h,CURLOPT_PROXYPASSWORD,pass.s.c_str());}
        set(request.h,CURLOPT_OPENSOCKETFUNCTION,exact_peer_socket);set(request.h,CURLOPT_OPENSOCKETDATA,&peer);
        set(request.h,CURLOPT_PROTOCOLS_STR,"http");set(request.h,CURLOPT_FOLLOWLOCATION,0L);set(request.h,CURLOPT_NETRC,static_cast<long>(CURL_NETRC_IGNORED));
        set(request.h,CURLOPT_PROXY_SSL_VERIFYPEER,1L);set(request.h,CURLOPT_PROXY_SSL_VERIFYHOST,2L);
        set(request.h,CURLOPT_CONNECTTIMEOUT_MS,6000L);set(request.h,CURLOPT_TIMEOUT_MS,9000L);set(request.h,CURLOPT_NOSIGNAL,1L);
        set(request.h,CURLOPT_XFERINFOFUNCTION,exact_peer_progress);set(request.h,CURLOPT_XFERINFODATA,&peer);set(request.h,CURLOPT_NOPROGRESS,0L);
        if(stop.stop_requested()||!alive()||curl_easy_perform(request.h)!=CURLE_OK||peer.denied||stop.stop_requested()||!alive())return false;
        char* actual_ip=nullptr;long actual_port=0,connect_code=0;std::array<unsigned char,16> actual{};
        if(curl_easy_getinfo(request.h,CURLINFO_PRIMARY_IP,&actual_ip)!=CURLE_OK||!actual_ip||
           curl_easy_getinfo(request.h,CURLINFO_PRIMARY_PORT,&actual_port)!=CURLE_OK||actual_port!=profile.port||
           InetPtonW(peer.family,wide(actual_ip).c_str(),actual.data())!=1||actual!=peer.bytes||
           curl_easy_getinfo(request.h,CURLINFO_HTTP_CONNECTCODE,&connect_code)!=CURLE_OK||connect_code!=200)return false;
        curl_socket_t active_socket=CURL_SOCKET_BAD;
        if(curl_easy_getinfo(request.h,CURLINFO_ACTIVESOCKET,&active_socket)!=CURLE_OK||active_socket==CURL_SOCKET_BAD)return false;
        established=true;if(!on_connected())return true;
        const auto client=static_cast<SOCKET>(local_socket);
        struct Flow{std::array<char,16384> bytes{};std::size_t begin=0,end=0;bool eof=false;};
        Flow to_proxy,to_client;
        using Clock=std::chrono::steady_clock;
        auto last=Clock::now();std::optional<Clock::time_point> local_drain;
        while(!stop.stop_requested()&&alive()&&Clock::now()-last<std::chrono::minutes(10)){
            bool moved=false;
            if(!to_proxy.eof&&to_proxy.begin==to_proxy.end){
                auto n=recv(client,to_proxy.bytes.data(),static_cast<int>(to_proxy.bytes.size()),0);
                if(n>0){to_proxy.begin=0;to_proxy.end=static_cast<std::size_t>(n);moved=true;}
                else if(n==0){to_proxy.eof=true;moved=true;}
                else if(WSAGetLastError()!=WSAEWOULDBLOCK)break;
            }
            if(to_proxy.begin<to_proxy.end){
                std::size_t sent=0;auto code=curl_easy_send(request.h,to_proxy.bytes.data()+to_proxy.begin,to_proxy.end-to_proxy.begin,&sent);
                if(code!=CURLE_OK&&code!=CURLE_AGAIN)break;
                if(sent){to_proxy.begin+=sent;moved=true;}
            }
            if(to_proxy.eof&&to_proxy.begin==to_proxy.end&&!local_drain)local_drain=Clock::now()+std::chrono::seconds(5);
            if(!to_client.eof&&to_client.begin==to_client.end){
                std::size_t got=0;auto code=curl_easy_recv(request.h,to_client.bytes.data(),to_client.bytes.size(),&got);
                if(code!=CURLE_OK&&code!=CURLE_AGAIN)break;
                if(got){to_client.begin=0;to_client.end=got;moved=true;}
                else if(code==CURLE_OK){to_client.eof=true;moved=true;}
            }
            if(to_client.begin<to_client.end){
                auto n=send(client,to_client.bytes.data()+to_client.begin,static_cast<int>(to_client.end-to_client.begin),0);
                if(n>0){to_client.begin+=static_cast<std::size_t>(n);moved=true;}
                else if(n==0||WSAGetLastError()!=WSAEWOULDBLOCK)break;
            }
            if(to_client.eof&&to_client.begin==to_client.end){shutdown(client,SD_SEND);break;}
            if(local_drain&&Clock::now()>=*local_drain&&to_client.begin==to_client.end)break;
            if(moved)last=Clock::now();else std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    }catch(...){}
    return established;
}
ProfileHealth scan_profile(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& target,int expected_status,const std::string& marker,std::stop_token stop){
    if(classic_proxy_protocol(profile))return probe_classic_proxy(profile,target,expected_status,marker,stop);
    return probe_profile(exe,profile,target,expected_status,marker,stop);
}

namespace {
ProfileHealth scan_https_pair(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& first,const Url& second,std::stop_token stop){
    if(!first.secure()||!second.secure())return {ProfileHealthState::unavailable,0,0,"Требуется HTTPS"};
    if(classic_proxy_protocol(profile)){
        auto test=[&](const Url& target){return probe_classic_proxy(profile,target,204,{},stop);};
        return try_https_targets(first,second,test,stop);
    }
    return probe_profile_targets(exe,profile,first,204,{},stop,&second);
}
}
namespace {
SourceTcpCheck source_tcp_impl(const GatewayProfile& p,std::stop_token stop,bool owned){
    SourceTcpCheck result;
    // UDP transports are not rejected by a TCP-only preflight.
    const bool tcp_stream=p.protocol=="vless"||p.protocol=="vmess"||p.protocol=="trojan"||p.protocol=="ss"||p.protocol=="shadowsocks";
    const bool tcp=classic_proxy_protocol(p)||(tcp_stream&&(p.transport=="tcp"||p.transport=="ws"||p.transport=="grpc"||p.transport=="httpupgrade"||p.transport=="xhttp"||p.transport=="http"||p.transport=="h2"))||p.protocol=="anytls"||p.singbox_tcp_only();
    if(!tcp)return result;result.applicable=true;
    if(!p.port||(!(owned&&p.host=="127.0.0.1")&&!public_source_ipv4(p.host)&&!public_source_ipv6(p.host)))return result;
    if(stop.stop_requested()){result.cancelled=true;return result;}
    struct Wsa{WSADATA data{};int error=WSAStartup(MAKEWORD(2,2),&data);~Wsa(){if(!error)WSACleanup();}};static Wsa wsa;if(wsa.error)return result;
    sockaddr_storage target{};int size=0,family=0;auto host=wide(p.host);auto* v4=reinterpret_cast<sockaddr_in*>(&target);auto* v6=reinterpret_cast<sockaddr_in6*>(&target);
    if(InetPtonW(AF_INET,host.c_str(),&v4->sin_addr)==1){family=AF_INET;v4->sin_family=AF_INET;v4->sin_port=htons(p.port);size=sizeof(*v4);}
    else if(InetPtonW(AF_INET6,host.c_str(),&v6->sin6_addr)==1){family=AF_INET6;v6->sin6_family=AF_INET6;v6->sin6_port=htons(p.port);size=sizeof(*v6);}else return result;
    struct Socket{SOCKET h=INVALID_SOCKET;~Socket(){if(h!=INVALID_SOCKET)closesocket(h);}} sock;
    sock.h=socket(family,SOCK_STREAM,IPPROTO_TCP);if(sock.h==INVALID_SOCKET)return result;u_long nonblock=1;if(ioctlsocket(sock.h,FIONBIO,&nonblock)!=0)return result;
    auto started=std::chrono::steady_clock::now(),deadline=started+std::chrono::milliseconds(1500);
    result.connect_attempted=true;int rc=connect(sock.h,reinterpret_cast<sockaddr*>(&target),size);
    auto attributable=[](int code){return code==WSAECONNREFUSED||code==WSAETIMEDOUT;};
    const int initial=rc==0?0:WSAGetLastError();if(rc==0)result.connected=true;
    else if(initial==WSAEWOULDBLOCK){
        while(!stop.stop_requested()&&std::chrono::steady_clock::now()<deadline){
            fd_set write,errors;FD_ZERO(&write);FD_ZERO(&errors);FD_SET(sock.h,&write);FD_SET(sock.h,&errors);timeval tv{0,100000};
            rc=select(0,nullptr,&write,&errors,&tv);if(rc==SOCKET_ERROR)break;if(rc>0&&(FD_ISSET(sock.h,&write)||FD_ISSET(sock.h,&errors))){int error=0,n=sizeof(error);if(getsockopt(sock.h,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&n)==0){result.connected=error==0&&!FD_ISSET(sock.h,&errors);result.remote_failure=attributable(error);}break;}
        }
        if(!result.connected&&!stop.stop_requested()&&std::chrono::steady_clock::now()>=deadline)result.remote_failure=true;
    }else result.remote_failure=attributable(initial);
    result.cancelled=stop.stop_requested();if(result.cancelled){result.connected=false;result.remote_failure=false;}
    if(result.connected)result.ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
    return result;
}
}
SourceTcpCheck source_tcp_preflight(const GatewayProfile& pinned,std::stop_token stop){return source_tcp_impl(pinned,stop,false);}
SourceTcpCheck source_tcp_preflight_fixture(const GatewayProfile& owned,std::stop_token stop){if(owned.host!="127.0.0.1")return {};return source_tcp_impl(owned,stop,true);}
ProfileHealth scan_source_profile(const std::filesystem::path& exe,const GatewayProfile& profile,std::stop_token stop){
    return scan_https_pair(exe,profile,Url::parse("https://www.gstatic.com/generate_204"),Url::parse("https://cp.cloudflare.com/generate_204"),stop);
}
ProfileHealth scan_source_profile_fixture(const std::filesystem::path& exe,const GatewayProfile& profile,const Url& first,const Url& second,std::stop_token stop){
    const auto owned=[](const Url& u){return u.secure()&&(u.host=="127.0.0.1"||u.host=="contour-ci.example.com");};
    if(!owned(first)||!owned(second)||first.port!=second.port||(profile.protocol!="direct"&&profile.host!="127.0.0.1"))
        return {ProfileHealthState::unavailable,0,0,"Недопустимый адрес теста"};
    return scan_https_pair(exe,profile,first,second,stop);
}

DnsHealth probe_doh(const Url& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop){
    DnsHealth result;const auto started=std::chrono::steady_clock::now();
    try{
        if(!endpoint.secure())throw std::invalid_argument("DoH требует HTTPS");
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};if(std::chrono::steady_clock::now()-started>std::chrono::seconds(12))throw std::runtime_error("Истекло время проверки DoH");};check();
        auto packet=dns_wire_query(domain,type);
        struct Internet{HINTERNET h;~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;explicit Internet(HINTERNET value):h(value){}};
        auto fail=[](const char* text){throw std::runtime_error(std::string(text)+" (Windows "+std::to_string(GetLastError())+")");};
        // Native Windows HTTP/2 + Schannel; no external HTTP runtime or system proxy.
        // A system TUN can still affect the current network path.
        Internet session(WinHttpOpen(L"ContourScopePro/Windows DoH",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
        if(!session.h)fail("DoH: WinHTTP");
        if(!WinHttpSetTimeouts(session.h,3000,3000,3000,4000))fail("DoH: тайм-аут");
        DWORD protocol=WINHTTP_PROTOCOL_FLAG_HTTP2;
        if(!WinHttpSetOption(session.h,WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL,&protocol,sizeof(protocol))){
            auto code=GetLastError();if(code!=ERROR_WINHTTP_INVALID_OPTION&&code!=ERROR_INVALID_PARAMETER)fail("DoH: не удалось включить HTTP/2");
        }
        auto name=wide(endpoint.host),path=wide(endpoint.path);
        Internet connection(WinHttpConnect(session.h,name.c_str(),endpoint.port,0));if(!connection.h)fail("DoH: подключение");
        const wchar_t* accept[]={L"application/dns-message",nullptr};
        Internet request(WinHttpOpenRequest(connection.h,L"POST",path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE));
        if(!request.h)fail("DoH: запрос");
        DWORD disable=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)))fail("DoH: параметры");
        const wchar_t header[]=L"Content-Type: application/dns-message\r\n";
        const auto length=static_cast<DWORD>(packet.size());check();result.request_attempted=true;
        auto network_failure=[&](const char* stage,DWORD code){check();result.upstream_nonresponse=result.http_code==0&&(code==ERROR_WINHTTP_TIMEOUT||code==ERROR_WINHTTP_CANNOT_CONNECT);throw std::runtime_error(std::string(stage)+" (Windows "+std::to_string(code)+")");};
        if(!WinHttpSendRequest(request.h,header,static_cast<DWORD>(-1L),packet.data(),length,length,0))network_failure("DoH: отправка HTTPS",GetLastError());
        check();if(!WinHttpReceiveResponse(request.h,nullptr))network_failure("DoH: ответ HTTPS",GetLastError());check();
        DWORD status=0,size=sizeof(status);if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX))fail("DoH: код HTTP");
        result.http_code=static_cast<int>(status);
        // This is the remote socket address of the authenticated DoH HTTPS
        // connection, not an A/AAAA target answer. Optional on older Windows.
        WINHTTP_CONNECTION_INFO info{};info.cbSize=sizeof(info);DWORD info_size=sizeof(info);
        if(WinHttpQueryOption(request.h,WINHTTP_OPTION_CONNECTION_INFO,&info,&info_size)){
            const auto* addr=reinterpret_cast<const sockaddr*>(&info.RemoteAddress);char buffer[INET6_ADDRSTRLEN]{};
            if(addr->sa_family==AF_INET){auto* v4=reinterpret_cast<const sockaddr_in*>(addr);if(InetNtopA(AF_INET,const_cast<IN_ADDR*>(&v4->sin_addr),buffer,sizeof(buffer)))result.endpoint_peer=buffer;}
            else if(addr->sa_family==AF_INET6){auto* v6=reinterpret_cast<const sockaddr_in6*>(addr);if(InetNtopA(AF_INET6,const_cast<IN6_ADDR*>(&v6->sin6_addr),buffer,sizeof(buffer)))result.endpoint_peer=buffer;}
        }
        DWORD used=0;size=sizeof(used);
        if(WinHttpQueryOption(request.h,WINHTTP_OPTION_HTTP_PROTOCOL_USED,&used,&size))result.http_protocol=(used&WINHTTP_PROTOCOL_FLAG_HTTP2)?"HTTP/2":"HTTP/1.x";
        if(status!=200)throw std::runtime_error("DoH HTTP "+std::to_string(status));
        std::array<wchar_t,256> mime{};size=static_cast<DWORD>(mime.size()*sizeof(wchar_t));
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_CONTENT_TYPE,WINHTTP_HEADER_NAME_BY_INDEX,mime.data(),&size,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("DoH Content-Type отсутствует");
        auto content=trim(utf8(std::wstring(mime.data())));std::transform(content.begin(),content.end(),content.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});auto sep=content.find(';');if(sep!=std::string::npos)content=trim(content.substr(0,sep));
        if(content!="application/dns-message")throw std::runtime_error("Ответ не является DNS-сообщением");
        std::string body;std::array<char,4096> chunk{};
        for(;;){check();DWORD got=0;if(!WinHttpReadData(request.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got)){check();fail("DoH: чтение ответа");}
            if(!got)break;if(body.size()+got>body_limit)throw std::runtime_error("Ответ DoH превышает лимит");body.append(chunk.data(),got);}
        check();auto response=dns_wire_answer(packet,body);result.valid_resolver_reply=!response.truncated;result.rcode=response.rcode;result.addresses=response.addresses;result.values=std::move(response.values);
        if(response.truncated||response.rcode){result.state=DnsHealthState::dns_error;result.detail=response.truncated?"DNS ответ усечён":"DNS RCODE "+std::to_string(response.rcode);}
        else if(!response.addresses){result.state=DnsHealthState::no_address;result.detail="DNS отвечает, адресов этого типа нет";}
        else {result.state=DnsHealthState::answered;result.detail="DNS ответ подтверждён, адресов: "+std::to_string(response.addresses);}
    }catch(const Cancelled&){result.state=DnsHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=stop.stop_requested()?DnsHealthState::cancelled:DnsHealthState::transport_error;result.detail=stop.stop_requested()?"Отменено":e.what();}
    result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
    if(!result.http_protocol.empty())result.detail+=" · "+result.http_protocol;
    return result;
}

DnsHealth probe_custom_dns(const std::string& raw,const std::string& transport,const std::string& domain,std::uint16_t type,std::stop_token stop){
    DnsHealth result;
    try{
        auto endpoint=parse_custom_dns_endpoint(raw,transport);if(stop.stop_requested()){result.state=DnsHealthState::cancelled;result.detail="Отменено";return result;}
        std::vector<std::string> peers;if(public_source_ipv4(endpoint.host)||public_source_ipv6(endpoint.host))peers.push_back(endpoint.host);else peers=resolve_source_host(endpoint.host,stop);
        if(stop.stop_requested()){result.state=DnsHealthState::cancelled;result.detail="Отменено";return result;}
        endpoint.pinned_peer=choose_public_source_address(peers);
        return probe_secure_dns(endpoint,domain,type,stop);
    }catch(const std::exception& e){result.state=stop.stop_requested()?DnsHealthState::cancelled:DnsHealthState::transport_error;result.detail=stop.stop_requested()?"Отменено":e.what();return result;}
}
static DnsHealth probe_secure_dns_impl(const SecureDnsEndpoint& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop,bool fixture){
    DnsHealth result;auto begun=std::chrono::steady_clock::now(),query_start=begun;bool measured=false;
    const auto kind=endpoint.transport==SecureDnsTransport::doh?"DoH":endpoint.transport==SecureDnsTransport::dot?"DoT":"DoQ";
    try{
        auto check=[&]{if(stop.stop_requested())throw Cancelled{};if(std::chrono::steady_clock::now()-begun>std::chrono::seconds(22))throw std::runtime_error("Истекло время защищённого DNS");};check();
        auto packet=dns_wire_query(domain,type);
        NativeGateway gateway;if(fixture)gateway.start_dns_route(bundled_xray(),endpoint,{domain},true);else gateway.start_dns_probe(bundled_xray(),endpoint,domain);
        for(;;){check();auto phase=gateway.poll();if(phase==GatewayPhase::listening)break;if(phase==GatewayPhase::error||phase==GatewayPhase::off)throw std::runtime_error(gateway.error().empty()?"Защищённый DNS шлюз не запущен":gateway.error());std::this_thread::sleep_for(std::chrono::milliseconds(40));}
        struct Wsa{Wsa(){WSADATA d{};if(WSAStartup(MAKEWORD(2,2),&d)!=0)throw std::runtime_error("Winsock недоступен");}~Wsa(){WSACleanup();}} wsa;
        struct Socket{SOCKET h=INVALID_SOCKET;~Socket(){if(h!=INVALID_SOCKET)closesocket(h);}} s;
        s.h=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s.h==INVALID_SOCKET)throw std::runtime_error("Не удалось открыть локальное DNS соединение");
        u_long nonblock=1;if(ioctlsocket(s.h,FIONBIO,&nonblock))throw std::runtime_error("Локальный DNS socket");
        auto wait=[&](bool wr){for(;;){check();fd_set f,err;FD_ZERO(&f);FD_ZERO(&err);FD_SET(s.h,&f);FD_SET(s.h,&err);timeval tv{0,100000};auto n=select(0,wr?nullptr:&f,wr?&f:nullptr,&err,&tv);if(n<0||FD_ISSET(s.h,&err))throw std::runtime_error("Ошибка локального DNS соединения");if(n>0&&FD_ISSET(s.h,&f))return;}};
        sockaddr_in target{};target.sin_family=AF_INET;target.sin_addr.s_addr=htonl(INADDR_LOOPBACK);target.sin_port=htons(gateway.port());
        if(connect(s.h,reinterpret_cast<const sockaddr*>(&target),sizeof(target))==SOCKET_ERROR){if(WSAGetLastError()!=WSAEWOULDBLOCK)throw std::runtime_error("Локальный DNS шлюз недоступен");wait(true);int error=0,size=sizeof(error);if(getsockopt(s.h,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&size)||error)throw std::runtime_error("Отказ локального DNS шлюза");}
        if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Владелец локального DNS шлюза потерян");
        std::string framed;framed.push_back(static_cast<char>(packet.size()>>8));framed.push_back(static_cast<char>(packet.size()&255));framed+=packet;
        query_start=std::chrono::steady_clock::now();measured=true;
        std::size_t offset=0;while(offset<framed.size()){wait(true);auto n=send(s.h,framed.data()+offset,static_cast<int>(framed.size()-offset),0);if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0)throw std::runtime_error("Не удалось отправить DNS пакет");offset+=n;}
        result.request_attempted=true;
        auto receive=[&](std::size_t size){std::string out(size,'\0');std::size_t received=0;while(received<size){wait(false);auto n=recv(s.h,out.data()+received,static_cast<int>(size-received),0);if(n==SOCKET_ERROR&&WSAGetLastError()==WSAEWOULDBLOCK)continue;if(n<=0)throw std::runtime_error("Защищённый DNS не ответил");received+=n;}return out;};
        const auto length=receive(2);auto bytes=(static_cast<unsigned char>(length[0])<<8)|static_cast<unsigned char>(length[1]);
        if(bytes<12)throw std::runtime_error("Неверный размер DNS ответа");auto reply=receive(static_cast<std::size_t>(bytes));check();
        if(gateway.poll()!=GatewayPhase::listening)throw std::runtime_error("Владелец локального DNS шлюза потерян");
        auto response=dns_wire_answer(packet,reply);result.valid_resolver_reply=!response.truncated&&response.rcode!=2;result.rcode=response.rcode;result.addresses=response.addresses;result.values=std::move(response.values);
        if(response.truncated||response.rcode){result.state=DnsHealthState::dns_error;result.detail=response.truncated?"Ответ DNS усечён":"DNS RCODE "+std::to_string(response.rcode);if(response.rcode==2)result.detail+=" (сервер или защищённый транспорт не ответил)";}
        else if(!response.addresses){result.state=DnsHealthState::no_address;result.detail="DNS отвечает, адресов этого типа нет";}
        else{result.state=DnsHealthState::answered;result.detail="DNS ответ подтверждён, адресов: "+std::to_string(response.addresses);}
        if(result.state==DnsHealthState::answered||result.state==DnsHealthState::no_address)result.http_protocol=endpoint.transport==SecureDnsTransport::doh?"HTTPS/TLS":endpoint.transport==SecureDnsTransport::dot?"TLS/TCP":"QUIC/TLS";
    }catch(const Cancelled&){result.state=DnsHealthState::cancelled;result.detail="Отменено";}
    catch(const std::exception& e){result.state=stop.stop_requested()?DnsHealthState::cancelled:DnsHealthState::transport_error;result.detail=stop.stop_requested()?"Отменено":e.what();}
    result.latency_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-(measured?query_start:begun)).count();
    result.detail=std::string(kind)+" · "+result.detail;return result;
}

DnsHealth probe_secure_dns(const SecureDnsEndpoint& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop){return probe_secure_dns_impl(endpoint,domain,type,stop,false);}
DnsHealth probe_custom_dns_fixture(const SecureDnsEndpoint& endpoint,const std::string& domain,std::uint16_t type,std::stop_token stop){
    const bool named_doh=endpoint.transport==SecureDnsTransport::doh&&(endpoint.host=="contour-ci.example.com"||endpoint.host=="wrong.contour-ci.example.com");
    if((endpoint.transport!=SecureDnsTransport::doh&&endpoint.transport!=SecureDnsTransport::dot)||endpoint.pinned_peer!="127.0.0.1"||(endpoint.host!="127.0.0.1"&&!named_doh)||(domain!="contour-ci.example.com"&&domain!="contour-owned-dns.test"))throw std::invalid_argument("Owned custom DNS fixture required");
    return probe_secure_dns_impl(endpoint,domain,type,stop,true);
}

namespace {
DnsMatrixRow matrix_probe(std::string id,std::string name,std::string transport,const std::string& endpoint,const std::vector<DnsMatrixTarget>& targets,bool fixture,std::stop_token stop,const std::function<bool()>& unchanged){
    const auto fresh=[&]{return !stop.stop_requested()&&(!unchanged||unchanged());};
    DnsMatrixRow row;row.id=std::move(id);row.name=std::move(name);row.transport=std::move(transport);row.endpoint=endpoint;row.requested=targets.size();
    if(targets.empty()||targets.size()>24)return row;
    long long sum=0;std::size_t measurements=0;
    for(const auto& target:targets){
        if(!fresh())break;
        DnsMatrixHost host;host.target=target;
        if(!target.target.secure()||!public_source_hostname(target.target.host)||(fixture&&target.target.host!="contour-ci.example.com"))return row;
        try{
            if(custom_dns_id(row.id)&&!fixture){host.a=probe_custom_dns(endpoint,row.transport,target.target.host,1,stop);if(!fresh())break;host.aaaa=probe_custom_dns(endpoint,row.transport,target.target.host,28,stop);}
            else if(row.transport=="doh"){
                auto url=Url::parse(endpoint);
                host.a=probe_doh(url,target.target.host,1,stop);if(!fresh())break;host.aaaa=probe_doh(url,target.target.host,28,stop);
            }else if(row.transport=="dot"||row.transport=="doq"){
                auto secure=parse_secure_dns_endpoint(endpoint,row.transport=="dot"?SecureDnsTransport::dot:SecureDnsTransport::doq);
                host.a=probe_secure_dns(secure,target.target.host,1,stop);if(!fresh())break;host.aaaa=probe_secure_dns(secure,target.target.host,28,stop);
            }else return row;
            auto https=[&](const DnsHealth& answer,bool v6)->std::optional<ProfileHealth>{
                if(!fresh()||answer.state!=DnsHealthState::answered)return {};
                for(const auto& ip:answer.values){
                    const bool permitted=fixture?(!v6&&ip=="127.0.0.1"):(v6?public_source_ipv6(ip):public_source_ipv4(ip));
                    if(permitted)return fixture?probe_dns_address_https_fixture(target.target,ip,stop):probe_dns_address_https(target.target,ip,stop);
                }return {};
            };
            host.ipv4=https(host.a,false);host.ipv6=https(host.aaaa,true);
        }catch(const std::exception& e){host.a.detail=host.aaaa.detail=e.what();}
        if(!fresh())break;
        const auto response=[](const std::optional<ProfileHealth>& p){return p&&p->state==ProfileHealthState::reachable&&p->http_code>=100&&p->http_code<=599;};
        const auto ok=[&](const std::optional<ProfileHealth>& p){return response(p)&&p->http_code>=200&&p->http_code<400;};
        if(ok(host.ipv4)||ok(host.ipv6))++row.https_ok;
        if(response(host.ipv4)||response(host.ipv6))++row.http_response;
        auto usable=[&](const DnsHealth& h,bool v6){return h.state==DnsHealthState::answered&&std::any_of(h.values.begin(),h.values.end(),[&](const std::string& ip){return fixture?(!v6&&ip=="127.0.0.1"):(v6?public_source_ipv6(ip):public_source_ipv4(ip));});};
        const bool have_a=usable(host.a,false),have_aaaa=usable(host.aaaa,true);
        if(have_a||have_aaaa)++row.dns_answered;
        if(have_a){sum+=host.a.latency_ms;++measurements;}if(have_aaaa){sum+=host.aaaa.latency_ms;++measurements;}
        row.hosts.push_back(std::move(host));
    }
    row.avg_dns_ms=measurements?sum/static_cast<long long>(measurements):0;
    row.complete=fresh()&&row.hosts.size()==row.requested;return row;
}
}
DnsMatrixRow probe_dns_matrix(std::string id,std::string name,std::string transport,const std::string& endpoint,const std::vector<DnsMatrixTarget>& targets,std::stop_token stop,const std::function<bool()>& unchanged){
    if(transport=="doh"){
        try{auto url=Url::parse(endpoint);if(!url.secure()||!(public_source_hostname(url.host)||public_source_ipv4(url.host)||public_source_ipv6(url.host)))return {};}catch(...){return {};}
    }
    return matrix_probe(std::move(id),std::move(name),std::move(transport),endpoint,targets,false,stop,unchanged);
}
DnsMatrixRow probe_dns_matrix_fixture(const Url& endpoint,const std::vector<DnsMatrixTarget>& targets,std::stop_token stop,const std::function<bool()>& unchanged){
    if(!endpoint.secure()||endpoint.host!="127.0.0.1"||std::any_of(targets.begin(),targets.end(),[&](const auto& t){return t.target.host!="contour-ci.example.com"||t.target.port!=endpoint.port;}))return {};
    return matrix_probe("fixture","Owned","doh",endpoint.string(),targets,true,stop,unchanged);
}
DnsTargetSignature dns_target_signature(const std::vector<DnsMatrixTarget>& targets){
    DnsTargetSignature sig;for(const auto& t:targets)sig.emplace(t.service,t.target.string());return sig;
}
bool dns_matrix_current(const DnsMatrixRow& row,const std::string& endpoint,const DnsTargetSignature& required,const DnsObservationStamp& initial,const DnsObservationStamp& now,bool batch_complete){
    if(!dns_observation_current(initial,now,batch_complete)||!row.complete||endpoint.empty()||row.endpoint!=endpoint||required.empty()||row.requested!=required.size()||row.hosts.size()!=required.size())return false;
    std::vector<DnsMatrixTarget> actual;for(const auto& host:row.hosts)actual.push_back(host.target);return dns_target_signature(actual)==required;
}
bool dns_matrix_precedes(const DnsMatrixRow& a,const DnsMatrixRow& b) noexcept{
    if(a.complete!=b.complete)return a.complete;
    if(a.https_ok!=b.https_ok)return a.https_ok>b.https_ok;
    if(a.http_response!=b.http_response)return a.http_response>b.http_response;
    if(a.dns_answered!=b.dns_answered)return a.dns_answered>b.dns_answered;
    if(a.dns_answered&&b.dns_answered&&a.avg_dns_ms!=b.avg_dns_ms)return a.avg_dns_ms<b.avg_dns_ms;
    if(a.id!=b.id)return a.id<b.id;return a.transport<b.transport;
}

}
