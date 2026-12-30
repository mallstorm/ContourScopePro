#include "contour/router_win.hpp"
#include "contour/lan_win.hpp"
#include "contour/network_scope_win.hpp"
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <string_view>
#include <array>
#include <curl/curl.h>
#include <algorithm>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
constexpr std::size_t max_body=1024*1024;
struct Runtime{Runtime(){if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK)throw std::runtime_error("HTTPS: libcurl недоступен");}~Runtime(){curl_global_cleanup();}};
struct Curl{CURL* p=nullptr;Curl(){static Runtime r;p=curl_easy_init();if(!p)throw std::runtime_error("HTTPS: не удалось создать соединение");}~Curl(){curl_easy_cleanup(p);}Curl(const Curl&)=delete;};
struct Headers{curl_slist* p=nullptr;~Headers(){curl_slist_free_all(p);}void add(const char* text){auto* next=curl_slist_append(p,text);if(!next)throw std::runtime_error("HTTPS: заголовки недоступны");p=next;}};
template<class T>void opt(CURL* p,CURLoption key,T value){if(curl_easy_setopt(p,key,value)!=CURLE_OK)throw std::runtime_error("HTTPS: не удалось установить политику");}
struct Sink{std::string body;bool overflow=false;~Sink(){if(!body.empty())SecureZeroMemory(body.data(),body.size());}};
std::size_t receive(char* data,std::size_t size,std::size_t n,void* opaque){
 auto& s=*static_cast<Sink*>(opaque);if(size&&n>max_body/size){s.overflow=true;return 0;}auto count=size*n;
 if(count>max_body-s.body.size()){s.overflow=true;return 0;}try{s.body.append(data,count);}catch(...){s.overflow=true;return 0;}return count;
}
int progress(void* opaque,curl_off_t,curl_off_t,curl_off_t,curl_off_t){return static_cast<const std::stop_token*>(opaque)->stop_requested()?1:0;}
bool path_allowed(RouterKind kind,const std::string& path,bool auth,const std::string& body){
 if(kind==RouterKind::routeros)return auth&&body.empty()&&(path=="/rest/system/identity"||path=="/rest/system/resource"||path=="/rest/interface"||path=="/rest/ip/dhcp-server/lease");
 if(kind!=RouterKind::openwrt||auth||path!="/ubus"||body.empty()||body.size()>4096)return false;
 // Transport defense in depth: only the same fixed read/session operations.
 try{auto j=Json::parse(body);if(j.value("jsonrpc",std::string{})!="2.0"||j.value("id",0)!=1||j.value("method",std::string{})!="call")return false;const auto& p=j.at("params");
    if(!p.is_array()||p.size()!=4||!p[0].is_string()||!p[1].is_string()||!p[2].is_string()||!p[3].is_object())return false;
    auto object=p[1].get<std::string>(),method=p[2].get<std::string>();const auto& args=p[3];
    if(object=="session"&&method=="login")return p[0]=="00000000000000000000000000000000"&&args.size()==3&&args.contains("username")&&args["username"].is_string()&&args.contains("password")&&args["password"].is_string()&&args.contains("timeout")&&args["timeout"]==60;
    if(object=="session"&&method=="destroy")return args.size()==1&&args.contains("ubus_rpc_session")&&args["ubus_rpc_session"]==p[0];
    if(object=="luci-rpc"&&method=="getDHCPLeases")return args.size()==1&&args.contains("family")&&args["family"]==4;
    return args.empty()&&((object=="system"&&(method=="board"||method=="info"))||(object=="network.interface"&&method=="dump")||(object=="dhcp"&&method=="ipv4leases"));
 }catch(...){return false;}
}
std::string cert_digest(const std::string& pem){
 struct Algorithm{BCRYPT_ALG_HANDLE h=nullptr;~Algorithm(){if(h)BCryptCloseAlgorithmProvider(h,0);}} alg;
 struct Hash{BCRYPT_HASH_HANDLE h=nullptr;~Hash(){if(h)BCryptDestroyHash(h);}} hash;
 if(BCryptOpenAlgorithmProvider(&alg.h,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)throw std::runtime_error("SHA-256 недоступен");
 if(BCryptCreateHash(alg.h,&hash.h,nullptr,0,nullptr,0,0)<0||BCryptHashData(hash.h,reinterpret_cast<PUCHAR>(const_cast<char*>(pem.data())),static_cast<ULONG>(pem.size()),0)<0)throw std::runtime_error("Не удалось вычислить SHA-256 PEM");
 std::array<unsigned char,32> bytes{};if(BCryptFinishHash(hash.h,bytes.data(),static_cast<ULONG>(bytes.size()),0)<0)throw std::runtime_error("Не удалось вычислить SHA-256 PEM");
 std::string out;for(auto b:bytes){out+="0123456789abcdef"[b>>4];out+="0123456789abcdef"[b&15];}return out;
}
// Actual DER of the verified endpoint leaf, not trust-store or user-provided PEM.
struct LeafEvidence{std::string digest,pin;};
LeafEvidence verified_leaf_identity(CURL* curl){
    try{
        curl_certinfo* chain=nullptr;if(curl_easy_getinfo(curl,CURLINFO_CERTINFO,&chain)!=CURLE_OK||!chain||chain->num_of_certs<1||chain->num_of_certs>64||!chain->certinfo||!chain->certinfo[0])return {};
        std::string pem;unsigned items=0;for(auto* item=chain->certinfo[0];item;item=item->next){if(++items>128||!item->data)return {};std::size_t length=0;while(length<=256*1024&&item->data[length])++length;if(length>256*1024)return {};std::string_view line(item->data,length);if(line.starts_with("Cert:")){if(!pem.empty())return {};pem=router_ca_pem(trim(std::string(line.substr(5))));}}
        if(pem.empty())return {};
        DWORD bytes=0;if(!CryptStringToBinaryA(pem.data(),static_cast<DWORD>(pem.size()),CRYPT_STRING_BASE64HEADER,nullptr,&bytes,nullptr,nullptr)||!bytes||bytes>256*1024)return {};
        std::string der(bytes,0);if(!CryptStringToBinaryA(pem.data(),static_cast<DWORD>(pem.size()),CRYPT_STRING_BASE64HEADER,reinterpret_cast<BYTE*>(der.data()),&bytes,nullptr,nullptr)||bytes!=der.size())return {};
        struct Cert{PCCERT_CONTEXT p;~Cert(){if(p)CertFreeCertificateContext(p);}} cert{CertCreateCertificateContext(X509_ASN_ENCODING,reinterpret_cast<const BYTE*>(der.data()),bytes)};
        if(!cert.p)return {};auto digest=cert_digest(der);DWORD n=0;BYTE* encoded=nullptr;
        if(!CryptEncodeObjectEx(X509_ASN_ENCODING,X509_PUBLIC_KEY_INFO,&cert.p->pCertInfo->SubjectPublicKeyInfo,CRYPT_ENCODE_ALLOC_FLAG,nullptr,&encoded,&n))return {digest,{}};
        struct Alloc{BYTE* p;~Alloc(){if(p)LocalFree(p);}} allocation{encoded};
        if(!encoded||!n||n>256*1024)return {digest,{}};
        auto hex=cert_digest(std::string(reinterpret_cast<const char*>(encoded),n));if(hex.size()!=64||!std::all_of(hex.begin(),hex.end(),[](char c){return(c>='0'&&c<='9')||(c>='a'&&c<='f');}))return {digest,{}};std::array<BYTE,32> raw{};
        auto nibble=[](char c){return c<='9'?c-'0':c-'a'+10;};for(std::size_t i=0;i<raw.size();++i)raw[i]=static_cast<BYTE>((nibble(hex[2*i])<<4)|nibble(hex[2*i+1]));
        DWORD size=0;if(!CryptBinaryToStringA(raw.data(),32,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&size)||size!=45)return {digest,{}};
        std::string base64(size,0);if(!CryptBinaryToStringA(raw.data(),32,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,base64.data(),&size)||size!=44)return {digest,{}};
        base64.resize(size);return {std::move(digest),"sha256//"+base64};
    }catch(...){return {};}
}
std::string verified_leaf_digest(CURL* curl){return verified_leaf_identity(curl).digest;}
RouterScopeEvidence current_router_scope(const RouterEndpoint& endpoint,const std::string& source){
    if(router_local_source(endpoint.origin.host)!=source)return {};
    if(endpoint.origin.host=="127.0.0.1"&&source=="127.0.0.1")return {"loopback-local-control",cert_digest("Contour owned local-loopback control"),true};
    const auto snapshot=observe_network_scope(false);std::optional<LanScope> found;
    for(const auto& scope:snapshot.scopes)if(scope.source==source&&lan_scope_contains(scope,endpoint.origin.host)){
        if(found)return {};found=scope;
    }
    if(!found)return {};
    auto key=lan_scope_receipt_key(*found);if(key.empty()||!snapshot.owns_exact_scope(*found))return {};
    return {key,snapshot.scope_digest(*found),false};
}
bool valid_pin(std::string_view pin){return pin.size()==52&&pin.starts_with("sha256//")&&pin.back()=='='&&std::all_of(pin.begin()+8,pin.end()-1,[](char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/';});}
struct PinnedPrereq{CURL* curl;const RouterEndpoint& endpoint;const std::string& source;const RouterPinnedIdentity& identity;const std::function<void()>& check_scope;std::stop_token stop;bool accepted=false;};
int pinned_prereq(void* opaque,char* remote,char* local,int remote_port,int)noexcept{
    auto& ctx=*static_cast<PinnedPrereq*>(opaque);try{
        ctx.accepted=false;if(ctx.stop.stop_requested()||!remote||!local||ctx.endpoint.origin.host!=remote||ctx.source!=local||remote_port!=ctx.endpoint.origin.port)return CURL_PREREQFUNC_ABORT;
        ctx.check_scope();const auto leaf=verified_leaf_identity(ctx.curl);
        if(leaf.digest!=ctx.identity.leaf_sha256||leaf.pin!=ctx.identity.spki_pin)return CURL_PREREQFUNC_ABORT;
        ctx.check_scope();ctx.accepted=true;return CURL_PREREQFUNC_OK;
    }catch(...){return CURL_PREREQFUNC_ABORT;}
}
RouterHttpReply transfer(const RouterEndpoint& endpoint,const std::string& source,const std::string& user,const std::string& secret,const std::string& path,bool auth,const std::string& body,const std::string& trusted_pem,Clock::time_point deadline,std::stop_token stop,std::string& observed_leaf,const RouterPinnedIdentity* pinned=nullptr,const std::function<void()>& check_scope={}){
 if(stop.stop_requested())throw std::runtime_error("Опрос отменён");if(!path_allowed(endpoint.kind,path,auth,body))throw std::runtime_error("Недопустимая операция API");
 if(router_local_source(endpoint.origin.host)!=source)throw std::runtime_error("Локальная сеть изменилась; опрос остановлен");
 auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();if(remaining<=0)throw std::runtime_error("Истекло время опроса роутера");
 Curl curl;Headers headers;Sink sink;auto* p=curl.p;auto url=endpoint.origin.origin()+path;std::array<char,CURL_ERROR_SIZE> error{};opt(p,CURLOPT_ERRORBUFFER,error.data());
 headers.add("Accept: application/json");headers.add("Accept-Encoding: identity");
 opt(p,CURLOPT_URL,url.c_str());opt(p,CURLOPT_PROTOCOLS_STR,"https");opt(p,CURLOPT_REDIR_PROTOCOLS_STR,"https");
 opt(p,CURLOPT_PROXY,"");opt(p,CURLOPT_NOPROXY,"*");opt(p,CURLOPT_FOLLOWLOCATION,0L);opt(p,CURLOPT_MAXREDIRS,0L);opt(p,CURLOPT_UNRESTRICTED_AUTH,0L);
 opt(p,CURLOPT_INTERFACE,source.c_str());opt(p,CURLOPT_IPRESOLVE,static_cast<long>(CURL_IPRESOLVE_V4));
 opt(p,CURLOPT_SSL_VERIFYPEER,1L);opt(p,CURLOPT_SSL_VERIFYHOST,2L);const bool certinfo=curl_easy_setopt(p,CURLOPT_CERTINFO,1L)==CURLE_OK;opt(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));
 std::optional<PinnedPrereq> prereq;if(pinned){
     if(!certinfo||!valid_pin(pinned->spki_pin)||!check_scope)throw std::runtime_error("Сохранённый TLS-ключ не подтверждён");
     prereq.emplace(PinnedPrereq{p,endpoint,source,*pinned,check_scope,stop,false});
     opt(p,CURLOPT_PINNEDPUBLICKEY,pinned->spki_pin.c_str());opt(p,CURLOPT_SSL_SESSIONID_CACHE,0L);
     opt(p,CURLOPT_PREREQFUNCTION,pinned_prereq);opt(p,CURLOPT_PREREQDATA,&*prereq);
 }
 if(!trusted_pem.empty()){curl_blob trust{const_cast<char*>(trusted_pem.data()),trusted_pem.size(),CURL_BLOB_COPY};opt(p,CURLOPT_CAINFO_BLOB,&trust);}
 opt(p,CURLOPT_NOSIGNAL,1L);opt(p,CURLOPT_VERBOSE,0L);opt(p,CURLOPT_FRESH_CONNECT,1L);opt(p,CURLOPT_FORBID_REUSE,1L);
 const auto budget=static_cast<long>(std::min<long long>(remaining,6000));opt(p,CURLOPT_CONNECTTIMEOUT_MS,budget);opt(p,CURLOPT_TIMEOUT_MS,budget);
 opt(p,CURLOPT_XFERINFOFUNCTION,progress);opt(p,CURLOPT_XFERINFODATA,&stop);opt(p,CURLOPT_NOPROGRESS,0L);
 opt(p,CURLOPT_WRITEFUNCTION,receive);opt(p,CURLOPT_WRITEDATA,&sink);opt(p,CURLOPT_MAXFILESIZE_LARGE,static_cast<curl_off_t>(max_body));
 if(auth){opt(p,CURLOPT_HTTPAUTH,static_cast<long>(CURLAUTH_BASIC));opt(p,CURLOPT_USERNAME,user.c_str());opt(p,CURLOPT_PASSWORD,secret.c_str());}
 if(!body.empty()){headers.add("Content-Type: application/json");opt(p,CURLOPT_POST,1L);opt(p,CURLOPT_POSTFIELDS,body.data());opt(p,CURLOPT_POSTFIELDSIZE_LARGE,static_cast<curl_off_t>(body.size()));}
 opt(p,CURLOPT_HTTPHEADER,headers.p);
 auto code=curl_easy_perform(p);if(pinned&&(!prereq->accepted||code==CURLE_SSL_PINNEDPUBKEYNOTMATCH||code==CURLE_ABORTED_BY_CALLBACK))throw std::runtime_error("Сохранённая точка TLS не подтверждена до отправки запроса");
 if(stop.stop_requested())throw std::runtime_error("Опрос отменён");
 if(sink.overflow||code==CURLE_FILESIZE_EXCEEDED)throw std::runtime_error("Ответ API превышает 1 МиБ");
 if(code!=CURLE_OK){if(code==CURLE_PEER_FAILED_VERIFICATION||code==CURLE_SSL_CERTPROBLEM||code==CURLE_SSL_CONNECT_ERROR){std::string_view detail(error.data());std::string reason="TLS "+std::to_string(static_cast<int>(code));if(detail.find("revocation status is unknown")!=std::string_view::npos||detail.find("CRYPT_E_NO_REVOCATION_CHECK")!=std::string_view::npos||detail.find("CRYPT_E_REVOCATION_OFFLINE")!=std::string_view::npos)reason+=" · статус отзыва не подтверждён";else if(detail.find("revoked")!=std::string_view::npos)reason+=" · сертификат отозван";else if(detail.find("untrusted root")!=std::string_view::npos)reason+=" · недоверенный корень";else if(detail.find("partial chain")!=std::string_view::npos||detail.find("chain is incomplete")!=std::string_view::npos)reason+=" · неполная цепочка";throw std::runtime_error("HTTPS: сертификат или TLS не подтверждены. Нужен доверенный сертификат с IP роутера. "+reason);}if(code==CURLE_OPERATION_TIMEDOUT)throw std::runtime_error("Роутер не ответил вовремя");throw std::runtime_error("Соединение с API не подтверждено");}
 char* remote=nullptr;char* local=nullptr;long status=0;
 if(curl_easy_getinfo(p,CURLINFO_PRIMARY_IP,&remote)!=CURLE_OK||!remote||endpoint.origin.host!=remote||curl_easy_getinfo(p,CURLINFO_LOCAL_IP,&local)!=CURLE_OK||!local||source!=local||curl_easy_getinfo(p,CURLINFO_RESPONSE_CODE,&status)!=CURLE_OK||status<100||status>599||router_local_source(endpoint.origin.host)!=source)throw std::runtime_error("Маршрут или статус API изменился; результат не подтверждён");
 observed_leaf=certinfo?verified_leaf_digest(p):std::string{};if(pinned&&observed_leaf!=pinned->leaf_sha256)throw std::runtime_error("TLS-отпечаток сохранённой точки изменился");return {static_cast<int>(status),std::move(sink.body)};
}
}
RouterScopeEvidence observe_router_scope(const RouterEndpoint& endpoint) noexcept{try{const auto canonical=router_endpoint(endpoint.kind,endpoint.origin.string());return current_router_scope(canonical,router_local_source(canonical.origin.host));}catch(...){return {};}}
RouterPinnedIdentity prepare_router_identity(const RouterEndpoint& raw,const std::string& trusted_pem,const RouterScopeEvidence& approved_scope,std::stop_token stop,std::function<bool()> approval_current){
    auto endpoint=router_endpoint(raw.kind,raw.origin.string());auto source=router_local_source(endpoint.origin.host);RouterScopeGuard guard(approved_scope);
    auto check=[&]{if(stop.stop_requested()||(approval_current&&!approval_current())||!guard.observe(current_router_scope(endpoint,source))||!guard.comparable()||(approval_current&&!approval_current()))throw std::runtime_error("Сохранённая локальная сеть не подтверждена");};
    check();const auto pem=trusted_pem.empty()?std::string{}:router_ca_pem(trusted_pem);const auto trust=pem.empty()?std::string("system"):cert_digest(pem);
    Curl curl;auto* p=curl.p;auto url=endpoint.origin.origin()+"/";
    opt(p,CURLOPT_URL,url.c_str());opt(p,CURLOPT_PROTOCOLS_STR,"https");opt(p,CURLOPT_REDIR_PROTOCOLS_STR,"https");opt(p,CURLOPT_PROXY,"");opt(p,CURLOPT_NOPROXY,"*");opt(p,CURLOPT_FOLLOWLOCATION,0L);
    opt(p,CURLOPT_INTERFACE,source.c_str());opt(p,CURLOPT_IPRESOLVE,static_cast<long>(CURL_IPRESOLVE_V4));opt(p,CURLOPT_SSL_VERIFYPEER,1L);opt(p,CURLOPT_SSL_VERIFYHOST,2L);opt(p,CURLOPT_SSLVERSION,static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    opt(p,CURLOPT_CERTINFO,1L);opt(p,CURLOPT_SSL_SESSIONID_CACHE,0L);opt(p,CURLOPT_FRESH_CONNECT,1L);opt(p,CURLOPT_CONNECT_ONLY,1L);opt(p,CURLOPT_NOSIGNAL,1L);opt(p,CURLOPT_VERBOSE,0L);
    if(!pem.empty()){curl_blob blob{const_cast<char*>(pem.data()),pem.size(),CURL_BLOB_COPY};opt(p,CURLOPT_CAINFO_BLOB,&blob);}
    opt(p,CURLOPT_CONNECTTIMEOUT_MS,6000L);opt(p,CURLOPT_TIMEOUT_MS,6000L);opt(p,CURLOPT_XFERINFOFUNCTION,progress);opt(p,CURLOPT_XFERINFODATA,&stop);opt(p,CURLOPT_NOPROGRESS,0L);
    if(curl_easy_perform(p)!=CURLE_OK)throw std::runtime_error("TLS сохранённой точки не подтверждён");
    char* remote=nullptr;char* local=nullptr;long port=0;
    if(curl_easy_getinfo(p,CURLINFO_PRIMARY_IP,&remote)!=CURLE_OK||!remote||endpoint.origin.host!=remote||curl_easy_getinfo(p,CURLINFO_LOCAL_IP,&local)!=CURLE_OK||!local||source!=local||curl_easy_getinfo(p,CURLINFO_PRIMARY_PORT,&port)!=CURLE_OK||port!=endpoint.origin.port)throw std::runtime_error("Точная TLS-точка не подтверждена");
    auto leaf=verified_leaf_identity(p);if(!valid_pin(leaf.pin)||router_scope_material(endpoint,trust,approved_scope.network_digest,leaf.digest).empty())throw std::runtime_error("TLS-отпечаток или ключ не подтверждены");
    check();return {endpoint.kind,endpoint.origin.origin(),trust,std::move(leaf.digest),std::move(leaf.pin),approved_scope};
}
Report diagnose_router(const RouterEndpoint& raw,const std::string& user,const std::string& secret,std::stop_token stop,const std::string& trusted_pem,const std::optional<RouterScopeEvidence>& approved_scope,std::function<bool()> approval_current,const std::optional<RouterPinnedIdentity>& pinned_identity){
 Report r;r.title=raw.kind==RouterKind::routeros?"Роутер · RouterOS":"Роутер · OpenWrt";r.target="local://router";r.started=utc_now();r.state=TaskState::running;r.route="HTTPS · собственная LAN";
 try{
    if(stop.stop_requested())throw std::runtime_error("Опрос отменён");if(approval_current&&!approval_current())throw std::runtime_error("Подтверждённый маршрут изменился; опрос не начат");auto endpoint=router_endpoint(raw.kind,raw.origin.string());r.target=endpoint.origin.origin();validate_router_credentials(user,secret);auto source=router_local_source(endpoint.origin.host);r.route+=" · исходный IPv4 "+source;auto deadline=Clock::now()+std::chrono::seconds(35);auto pem=trusted_pem.empty()?std::string{}:router_ca_pem(trusted_pem);const auto trust=pem.empty()?std::string("system"):cert_digest(pem);r.route+=pem.empty()?" · системное доверие TLS":" · PEM SHA-256 "+trust;
    const auto baseline=current_router_scope(endpoint,source);if(baseline.raw_key.empty())throw std::runtime_error("Точный локальный интерфейс роутера не подтверждён; опрос не начат");
    RouterScopeGuard scope(approved_scope?*approved_scope:baseline);if(!scope.observe(baseline))throw std::runtime_error("Локальная сеть с момента подтверждения изменилась; опрос не начат");std::string leaf;bool leaf_missing=false,leaf_changed=false,pinned_failure=false;if(baseline.loopback)r.route+=" · локальный контроль";
    auto check_scope=[&]{
        try{if((approval_current&&!approval_current())||!scope.observe(current_router_scope(endpoint,source))||(approval_current&&!approval_current()))throw std::runtime_error("Локальная сеть роутера изменилась; дальнейшие запросы остановлены");}
        catch(...){(void)scope.observe({});throw;}
    };
    if(pinned_identity){
        const auto& expected=*pinned_identity;if(!approved_scope||!scope.comparable()||expected.kind!=endpoint.kind||expected.origin!=endpoint.origin.origin()||expected.trust!=trust||expected.scope.raw_key!=scope.initial().raw_key||expected.scope.network_digest!=scope.initial().network_digest||expected.scope.loopback!=scope.initial().loopback||!valid_pin(expected.spki_pin)||router_scope_material(endpoint,trust,expected.scope.network_digest,expected.leaf_sha256).empty())throw std::runtime_error("Контекст сохранённой точки не подтверждён");
        const auto observed=prepare_router_identity(endpoint,pem,*approved_scope,stop,approval_current);if(observed.leaf_sha256!=expected.leaf_sha256||observed.spki_pin!=expected.spki_pin)throw std::runtime_error("TLS сохранённой точки изменился; данные входа не отправлены");check_scope();
    }
    auto data=read_router(endpoint.kind,user,secret,[&](const std::string& path,bool auth,const std::string& body,std::stop_token token){
        if(token.stop_requested())throw std::runtime_error("Опрос отменён");if(pinned_failure)throw std::runtime_error("Проверка сохранённой точки не подтверждена; дальнейшие запросы остановлены");if(leaf_changed)throw std::runtime_error("TLS-сертификат роутера изменился; дальнейшие запросы остановлены");check_scope();try{std::string observed;auto reply=transfer(endpoint,source,user,secret,path,auth,body,pem,deadline,token,observed,pinned_identity?&*pinned_identity:nullptr,check_scope);check_scope();if(observed.empty())leaf_missing=true;else if(leaf.empty())leaf=std::move(observed);else if(leaf!=observed){leaf_changed=true;throw std::runtime_error("TLS-сертификат роутера изменился; дальнейшие запросы остановлены");}return reply;}catch(...){if(pinned_identity)pinned_failure=true;check_scope();throw;}
    },stop);
    check_scope();if(pinned_failure)throw std::runtime_error("Сохранённая точка не подтверждена; результат не подтверждён");if(leaf_changed)throw std::runtime_error("TLS-сертификат роутера изменился; результат не подтверждён");
    r.facts=std::move(data.facts);if(!leaf.empty()&&!leaf_missing&&!leaf_changed)r.facts.push_back({"TLS leaf SHA-256","observed",leaf,0});else r.facts.push_back({"TLS leaf SHA-256","unavailable","Отпечаток не подтверждён во всех запросах; сравнение недоступно",0});
    if(scope.comparable()&&!leaf.empty()&&!leaf_missing&&!leaf_changed){
        const auto material=router_scope_material(endpoint,trust,scope.initial().network_digest,leaf);if(material.empty())throw std::runtime_error("Не подтверждён контекст снимка роутера");
        r.facts.push_back({"Router scope receipt","observed",cert_digest(material),0});
        r.facts.push_back({"Локальная сеть","observed",baseline.loopback?"Локальный контроль localhost (не внешняя сеть)":"Точная локальная сеть и доверие TLS подтверждены в наблюдениях",0});
    }else r.facts.push_back({"Router scope receipt","unavailable","Профиль локальной сети или TLS-отпечаток не подтверждён; ручное чтение без сравнения",0});
    r.facts.push_back({"Снимок","observed","Система: "+std::to_string(data.systems)+" · интерфейсы: "+std::to_string(data.interfaces)+" · аренды: "+std::to_string(data.leases)+(data.partial?" · неполный":""),0});r.state=TaskState::completed;r.result=data.partial?"router_partial":"router_read";
 }catch(const std::exception& e){r.state=stop.stop_requested()?TaskState::cancelled:TaskState::failed;r.result=stop.stop_requested()?"router_cancelled":"router_failed";r.facts.push_back({"Роутер","error",stop.stop_requested()?"Отменено":std::string(e.what()),0});}
 r.finished=utc_now();return r;
}
std::string read_router_ca_file(const std::filesystem::path& path){
 if(!path.is_absolute()||path.root_name().native().size()!=2)throw std::invalid_argument("Выберите локальный PEM-файл");
 auto type=GetDriveTypeW(path.root_path().c_str());if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)throw std::invalid_argument("Требуется локальный PEM-файл");
 struct File{HANDLE h;~File(){if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);}} file{CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr)};
 if(file.h==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось открыть PEM-файл");
 std::wstring final(32768,0);DWORD length=GetFinalPathNameByHandleW(file.h,final.data(),static_cast<DWORD>(final.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);if(!length||length>=final.size())throw std::runtime_error("Не удалось подтвердить локальный путь PEM");final.resize(length);if(final.size()<7||!final.starts_with(L"\\\\?\\")||final[5]!=L':'||final[6]!=L'\\')throw std::runtime_error("PEM: конечный путь не локальный");auto final_type=GetDriveTypeW(final.substr(4,3).c_str());if(final_type!=DRIVE_FIXED&&final_type!=DRIVE_REMOVABLE)throw std::runtime_error("PEM: конечный диск не локальный");
 BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file.h,&info)||GetFileType(file.h)!=FILE_TYPE_DISK||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>256*1024)throw std::runtime_error("Неверный или слишком большой PEM-файл");
 std::string bytes(info.nFileSizeLow,0);DWORD got=0;if(!ReadFile(file.h,bytes.data(),static_cast<DWORD>(bytes.size()),&got,nullptr)||got!=bytes.size())throw std::runtime_error("Не удалось полностью прочитать PEM");
 return router_ca_pem(std::move(bytes));
}

}
