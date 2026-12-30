#include "contour/subscription_win.hpp"
#include "contour/profiles_win.hpp"
#include "contour/platform.hpp"
#include "contour/protected_settings.hpp"
#include "contour/dns_health.hpp"
#include <fstream>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
namespace contour {
namespace {
struct Internet { HINTERNET h{};explicit Internet(HINTERNET x):h(x){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete; };
struct ClearText {std::string value;~ClearText(){if(!value.empty())SecureZeroMemory(value.data(),value.size());}};
[[noreturn]] void fail(const char* stage){auto code=GetLastError();throw std::runtime_error(std::string(stage)+" (Windows "+std::to_string(code)+")");}
}
static std::string download_body(const std::string& url,std::stop_token stop,std::size_t max_bytes=1024*1024,const SourceFetchValidators* validators=nullptr,SourceFetchResult* source_result=nullptr){
    Url target;try{target=Url::parse(url);if(!target.secure()||url.find('#')!=std::string::npos)throw std::invalid_argument("https");}catch(...){throw std::invalid_argument("Нужна корректная ссылка HTTPS на подписку без фрагмента или логина в адресе");}
    const auto begin=std::chrono::steady_clock::now();
    auto check=[&]{if(stop.stop_requested())throw std::runtime_error("Загрузка отменена");if(std::chrono::steady_clock::now()-begin>std::chrono::seconds(30))throw std::runtime_error("Истекло время загрузки подписки");};
    check();
    Internet session(WinHttpOpen(L"ContourScopePro/Windows",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session.h)fail("Не удалось открыть HTTPS");
    if(!WinHttpSetTimeouts(session.h,4000,4000,4000,5000))fail("Тайм-аут HTTPS");
    const auto host=wide(target.host);
    Internet connection(WinHttpConnect(session.h,host.c_str(),target.port,0));if(!connection.h)fail("Подключение HTTPS");
    // Redirects are never automatic: a secret in the subscription path/query must not be sent to another origin.
    for(int redirects=0;redirects<=3;++redirects){
        check();const auto path=wide(target.path);
        const wchar_t* accept[]={L"text/plain",L"application/octet-stream",L"*/*",nullptr};
        Internet request(WinHttpOpenRequest(connection.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,accept,WINHTTP_FLAG_SECURE));
        if(!request.h)fail("Запрос HTTPS");
        DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
        if(!WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))fail("Настройки HTTPS");
        std::wstring extra;
        auto valid_validator=[](const std::string& value){return !value.empty()&&value.size()<=512&&std::all_of(value.begin(),value.end(),[](unsigned char c){return c>=32&&c<127;});};
        if(validators&&redirects==0){if(valid_validator(validators->etag))extra+=L"If-None-Match: "+wide(validators->etag)+L"\r\n";if(valid_validator(validators->last_modified))extra+=L"If-Modified-Since: "+wide(validators->last_modified)+L"\r\n";}
        if(!WinHttpSendRequest(request.h,extra.empty()?WINHTTP_NO_ADDITIONAL_HEADERS:extra.c_str(),extra.empty()?0:static_cast<DWORD>(extra.size()),WINHTTP_NO_REQUEST_DATA,0,0,0))fail("Отправка HTTPS");
        check();if(!WinHttpReceiveResponse(request.h,nullptr))fail("Ответ HTTPS");
        check();DWORD status=0,bytes=sizeof(status);
        if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&bytes,WINHTTP_NO_HEADER_INDEX))fail("Код HTTP");
        if(status==304&&source_result&&redirects==0&&!extra.empty()){source_result->unchanged=true;source_result->validators=*validators;return {};}
        if(status>=300&&status<400){
            if(redirects==3)throw std::runtime_error("Слишком много перенаправлений подписки");
            std::array<wchar_t,4097> loc{};DWORD n=static_cast<DWORD>(loc.size()*sizeof(wchar_t));
            if(!WinHttpQueryHeaders(request.h,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,loc.data(),&n,WINHTTP_NO_HEADER_INDEX))throw std::runtime_error("Ссылка подписки перенаправлена без допустимого Location");
            std::string location;Url next;
            try{location=utf8(std::wstring(loc.data()));if(location.starts_with("/")&&!location.starts_with("//"))location=target.origin()+location;next=Url::parse(location);}catch(...){throw std::runtime_error("Неподдерживаемое перенаправление подписки");}
            if(next.origin()!=target.origin()||location.find('#')!=std::string::npos)throw std::runtime_error("Перенаправление на другой адрес отклонено. Введите конечную ссылку.");
            target=std::move(next);continue;
        }
        if(status!=200)throw std::runtime_error("Сервер подписки ответил HTTP "+std::to_string(status));
        if(source_result&&redirects==0){auto header=[&](DWORD code){std::array<wchar_t,513> text{};DWORD length=sizeof(text);if(!WinHttpQueryHeaders(request.h,code,WINHTTP_HEADER_NAME_BY_INDEX,text.data(),&length,WINHTTP_NO_HEADER_INDEX))return std::string{};auto value=utf8(std::wstring(text.data()));return valid_validator(value)?value:std::string{};};source_result->validators.etag=header(WINHTTP_QUERY_ETAG);source_result->validators.last_modified=header(WINHTTP_QUERY_LAST_MODIFIED);}
        ClearText body;std::array<char,16384> chunk{};
        while(true){
            check();DWORD got=0;if(!WinHttpReadData(request.h,chunk.data(),static_cast<DWORD>(chunk.size()),&got))fail("Чтение подписки");
            if(!got)break;if(body.value.size()+got>max_bytes)throw std::runtime_error("Загрузка превышает "+std::to_string(max_bytes/(1024*1024))+" МБ");
            body.value.append(chunk.data(),got);SecureZeroMemory(chunk.data(),got);
        }
        check();return std::move(body.value);
    }
    throw std::runtime_error("Перенаправление подписки не завершилось");
}
std::string download_xmltv_body(const std::string& url,std::stop_token stop){return download_body(url,stop,4*1024*1024);}
Playlist download_iptv_playlist(const std::string& url,std::stop_token stop){ClearText body{download_body(url,stop)};return parse_m3u(body.value);}
SubscriptionPlan download_subscription(const std::string& url,std::stop_token stop){return parse_subscription(download_body(url,stop));}
SourceFetchResult download_source_conditional(const std::string& url,const std::string& protocol,const SourceFetchValidators& validators,std::stop_token stop){SourceFetchResult result;auto body=download_body(url,stop,source_list_bytes,&validators,&result);if(!result.unchanged)result.plan=parse_source_list(std::move(body),protocol);return result;}
SubscriptionPlan download_source_list(const std::string& url,const std::string& protocol,std::stop_token stop){return download_source_conditional(url,protocol,{},stop).plan;}
namespace {
constexpr auto source_manifest_key="source-cache-manifest-v1";
constexpr std::size_t source_chunk_budget=400*1024,source_chunk_limit=192,source_row_limit=source_total_entries;
struct CacheManifest {std::string slot="b",fetched_at;std::size_t chunks=0,rows=0;bool source_states=false;};
CacheManifest source_manifest(const std::optional<std::string>& raw){
    if(!raw||raw->empty())return {};
    auto j=Json::parse(*raw);if(!j.is_object()||j.value("v",0)!=1)throw std::runtime_error("Кэш источников повреждён");
    if(j.contains("revision")){auto revision=j.at("revision").get<std::string>();if(revision.size()!=32||!std::all_of(revision.begin(),revision.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))throw std::runtime_error("Некорректная ревизия кэша источников");}
    CacheManifest m{j.at("slot").get<std::string>(),j.at("fetched_at").get<std::string>(),j.at("chunks").get<std::size_t>(),j.at("rows").get<std::size_t>(),j.value("source_states",false)};
    if((m.slot!="a"&&m.slot!="b")||m.fetched_at.size()>40||m.chunks>source_chunk_limit||m.rows>source_row_limit||(!m.chunks&&m.rows))throw std::runtime_error("Кэш источников повреждён");
    return m;
}
// All source-cache readers and writers across desktop/RDP sessions serialize,
// including different store directories. Unavailable access fails closed. Do not recover abandoned/uncertain ownership.
class SourceCacheWriter{
    HANDLE mutex_=nullptr;bool owned_=false;
public:
    explicit SourceCacheWriter(std::stop_token stop){
        if(stop.stop_requested())throw std::runtime_error("Сохранение списка источников отменено");
        mutex_=CreateMutexW(nullptr,FALSE,L"Global\\ContourScopeSourceCacheWriter-v1");
        if(!mutex_)throw std::runtime_error("Недоступна блокировка кэша источников");
        const auto started=GetTickCount64();
        try{for(;;){
            if(stop.stop_requested()||GetTickCount64()-started>=5000)throw std::runtime_error("Ожидание кэша источников отменено или истекло");
            const auto result=WaitForSingleObject(mutex_,50);
            if(result==WAIT_OBJECT_0){owned_=true;break;}
            if(result==WAIT_ABANDONED){ReleaseMutex(mutex_);throw std::runtime_error("Предыдущая запись кэша прервана; повторите явно");}
            if(result!=WAIT_TIMEOUT)throw std::runtime_error("Недоступна блокировка кэша источников");
        }}catch(...){CloseHandle(mutex_);mutex_=nullptr;throw;}
    }
    SourceCacheWriter(const SourceCacheWriter&)=delete;SourceCacheWriter& operator=(const SourceCacheWriter&)=delete;
    ~SourceCacheWriter(){if(owned_)ReleaseMutex(mutex_);if(mutex_)CloseHandle(mutex_);}
};
std::string source_cache_nonce(){
    std::array<unsigned char,16> bytes{};
    if(BCryptGenRandom(nullptr,bytes.data(),static_cast<ULONG>(bytes.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0)throw std::runtime_error("Не удалось создать ревизию кэша");
    std::string nonce;nonce.reserve(32);for(auto value:bytes){nonce+="0123456789abcdef"[value>>4];nonce+="0123456789abcdef"[value&15];}return nonce;
}
std::string source_chunk_key(const std::string& slot,std::size_t index){return "source-cache-dpapi-v1-"+slot+"-"+std::to_string(index);}
std::string source_state_key(const std::string& slot){return "source-cache-meta-dpapi-v2-"+slot;}
std::optional<SourceScanReceipt> parse_scan_receipt(const Json& row,const std::string& uri){
    try{
        if(!row.contains("scan_receipt"))return {};const auto& j=row.at("scan_receipt");
        if(!j.is_object()||j.size()!=7||!j.contains("v")||!j.at("v").is_number_integer()||j.at("v").get<std::int64_t>()!=1||
           !j.contains("utc")||!j.at("utc").is_number_integer())return {};
        const auto measured=j.at("result").get<std::string>();
        if(measured!="working"&&measured!="nonworking")return {};
        SourceScanReceipt receipt{j.at("profile").get<std::string>(),j.at("provenance").get<std::string>(),j.at("network").get<std::string>(),j.at("criteria").get<std::string>(),
            j.at("utc").get<std::int64_t>(),measured=="working"?IncrementalMeasured::working:IncrementalMeasured::nonworking};
        if(!receipt.valid()||receipt.profile!=profile_id(GatewayProfile::parse(uri)))return {};
        return receipt;
    }catch(...){return {};} // optional receipt corruption never rejects a valid legacy row or rewrites disk
}
Json encode_scan_receipt(const SourceScanReceipt& receipt,const std::string& uri){
    if(!receipt.valid()||receipt.profile!=profile_id(GatewayProfile::parse(uri)))throw std::runtime_error("Некорректная квитанция проверки источника");
    return {{"v",1},{"profile",receipt.profile},{"provenance",receipt.provenance},{"network",receipt.network},{"criteria",receipt.criteria},
            {"utc",receipt.measured_utc},{"result",receipt.measured==IncrementalMeasured::working?"working":"nonworking"}};
}
void validate_source_row(const SourceCacheRow& row){
    if(row.uri.empty()||row.uri.size()>4096||row.source.empty()||row.source.size()>256||row.source_id.size()>80||row.measured_at.size()>40||row.previous_state.size()>24||row.previous_https_ms<0||row.previous_https_ms>3600000||row.source_ids.size()>16||std::any_of(row.source_ids.begin(),row.source_ids.end(),[](const auto& id){return id.empty()||id.size()>80;})||GatewayProfile::parse(row.uri).protocol=="direct")throw std::runtime_error("Недопустимая запись источника");
}
}
namespace {
constexpr auto membership_key="incremental_membership";
std::optional<std::string> source_state_validator_digest(const Json& state,const IncrementalDigest& digest){
    try{
        const auto etag=state.value("etag",std::string{}),modified=state.value("last_modified",std::string{});
        auto result=incremental_source_validators(etag,modified,digest);
        if(result.empty()&&(!etag.empty()||!modified.empty()))return {};
        return result;
    }catch(...){return {};}
}
bool source_state_count_matches(const Json& state,std::size_t count){
    try{
        return state.is_object()&&state.contains("complete")&&state.at("complete").is_boolean()&&state.at("complete").get<bool>()&&
            state.contains("count")&&state.at("count").is_number_integer()&&state.at("count").get<std::int64_t>()==static_cast<std::int64_t>(count);
    }catch(...){return false;}
}
Json encode_membership(const IncrementalSourceMembership& m){
    return {{"v",1},{"definition",m.definition},{"content",m.content},{"validators",m.validators},{"count",m.count}};
}
std::optional<IncrementalSourceMembership> decode_membership(const Json& state){
    try{
        const auto& j=state.at(membership_key);if(!j.is_object()||j.size()!=5||!j.at("v").is_number_integer()||j.at("v").get<std::int64_t>()!=1||
            !j.at("count").is_number_integer())return {};
        IncrementalSourceMembership m{j.at("definition").get<std::string>(),j.at("content").get<std::string>(),j.at("validators").get<std::string>(),j.at("count").get<std::size_t>()};
        if(!m.valid())return {};return m;
    }catch(...){return {};}
}
}
std::optional<IncrementalSourceInventory> source_state_record_membership(Json& state,std::string definition,
    std::vector<std::string> canonical_ids,bool complete,bool ambiguous,const IncrementalDigest& digest,std::stop_token stop){
    if(!state.is_object())return {};
    state.erase(membership_key);
    if(stop.stop_requested()||!source_state_count_matches(state,canonical_ids.size()))return {};
    auto validators=source_state_validator_digest(state,digest);if(!validators)return {};
    auto inventory=IncrementalSourceInventory::build(std::move(definition),std::move(*validators),std::move(canonical_ids),complete,ambiguous,digest,stop);
    if(!inventory||stop.stop_requested())return {};
    state[membership_key]=encode_membership(inventory->membership());return inventory;
}
std::optional<IncrementalSourceInventory> source_state_reopen_membership(const Json& state,std::string_view definition,
    std::vector<std::string> canonical_ids,const IncrementalDigest& digest,std::stop_token stop){
    if(stop.stop_requested()||!source_state_count_matches(state,canonical_ids.size()))return {};
    auto saved=decode_membership(state);auto validators=source_state_validator_digest(state,digest);
    if(!saved||!validators||saved->definition!=definition||saved->validators!=*validators)return {};
    auto actual=IncrementalSourceInventory::build(std::string(definition),std::move(*validators),std::move(canonical_ids),true,false,digest,stop);
    if(!actual||actual->membership()!=*saved||stop.stop_requested())return {};
    return actual;
}
std::optional<IncrementalSourceInventory> source_cache_reopen_membership(const SourceCache& cache,const std::string& id,
    std::string_view definition,const IncrementalDigest& digest,std::stop_token stop){
    try{
        if(id.empty()||id.size()>80||!cache.source_states.is_object()||!cache.source_states.contains(id)||stop.stop_requested())return {};
        std::vector<std::string> ids;
        for(const auto& row:cache.rows){
            if(stop.stop_requested())return {};
            const auto links=std::count(row.source_ids.begin(),row.source_ids.end(),id);
            if(!links&&row.source_id!=id)continue;
            // A legacy primary ID is not independent proof of a complete source.
            if(links!=1||row.source_id.empty()||std::count(row.source_ids.begin(),row.source_ids.end(),row.source_id)!=1||std::set<std::string>(row.source_ids.begin(),row.source_ids.end()).size()!=row.source_ids.size()||ids.size()>=incremental_membership_cap)return {};
            ids.push_back(profile_id(GatewayProfile::parse(row.uri)));
        }
        return source_state_reopen_membership(cache.source_states.at(id),definition,std::move(ids),digest,stop);
    }catch(...){return {};}
}
SourceCacheRevision source_cache_revision(const Store& store){return {store.setting_value(source_manifest_key)};}
SourceCache load_source_cache(const Store& store,std::stop_token stop){
    SourceCacheWriter lock(stop);if(stop.stop_requested())throw std::runtime_error("Загрузка кэша отменена");const auto revision=source_cache_revision(store);auto m=source_manifest(revision.raw);SourceCache c{m.fetched_at,{}};c.revision=revision;if(m.source_states){c.source_states=read_protected_setting(store,source_state_key(m.slot));if(!c.source_states.is_object()||c.source_states.size()>128)throw std::runtime_error("Метаданные источника повреждены");}c.rows.reserve(m.rows);
    for(std::size_t i=0;i<m.chunks;++i){
        if(stop.stop_requested())throw std::runtime_error("Загрузка кэша отменена");auto chunk=read_protected_setting(store,source_chunk_key(m.slot,i));if(!chunk.is_array()||chunk.empty()||chunk.size()>m.rows-c.rows.size())throw std::runtime_error("Фрагмент кэша источников отсутствует или повреждён");
        for(const auto& j:chunk){SourceCacheRow row{j.at("uri").get<std::string>(),j.at("source").get<std::string>(),j.value("source_id",std::string{}),j.value("measured_at",std::string{}),j.value("previous_state",std::string{}),j.value("previous_https_ms",0LL),j.value("source_ids",std::vector<std::string>{})};validate_source_row(row);row.scan_receipt=parse_scan_receipt(j,row.uri);c.rows.push_back(std::move(row));}
    }
    if(stop.stop_requested())throw std::runtime_error("Загрузка кэша отменена");if(c.rows.size()!=m.rows)throw std::runtime_error("Кэш источников неполон");
    return c;
}
void save_source_cache(Store& store,const SourceCache& cache,std::stop_token stop,const std::function<bool()>& commit_guard,const SourceCacheRevision* expected_revision){
    const auto cancelled=[&]{if(stop.stop_requested())throw std::runtime_error("Сохранение списка источников отменено; прежний кэш оставлен");};cancelled();
    if(store.readonly()||cache.rows.size()>source_row_limit||cache.fetched_at.size()>40||cache.fetched_at.empty()||!cache.source_states.is_object()||cache.source_states.size()>128)throw std::runtime_error("Недопустимый кэш источников");
    SourceCacheWriter lock(stop);cancelled();const auto expected=store.setting_value(source_manifest_key);if(expected_revision&&expected!=expected_revision->raw)throw std::runtime_error("Кэш источников изменился после начала проверки; прежняя публикация отклонена");auto previous=source_manifest(expected);const auto slot=previous.slot=="a"?"b":"a";const auto nonce=source_cache_nonce();
    Json chunk=Json::array();std::size_t bytes=2,index=0;
    auto flush=[&]{
        cancelled();if(chunk.empty())return;if(index>=source_chunk_limit)throw std::runtime_error("Кэш источников превышает лимит");
        write_protected_setting(store,source_chunk_key(slot,index++),chunk);chunk=Json::array();bytes=2;
    };
    for(const auto& row:cache.rows){
        cancelled();validate_source_row(row);Json j={{"uri",row.uri},{"source",row.source}};if(!row.source_id.empty())j["source_id"]=row.source_id;if(!row.source_ids.empty())j["source_ids"]=row.source_ids;if(!row.measured_at.empty()){j["measured_at"]=row.measured_at;j["previous_state"]=row.previous_state;j["previous_https_ms"]=row.previous_https_ms;}if(row.scan_receipt)j["scan_receipt"]=encode_scan_receipt(*row.scan_receipt,row.uri);const auto size=j.dump().size()+1;if(bytes+size>source_chunk_budget)flush();bytes+=size;chunk.push_back(std::move(j));
    }
    flush();cancelled();write_protected_setting(store,source_state_key(slot),cache.source_states);cancelled();if(commit_guard&&!commit_guard())throw std::runtime_error("Точный текущий контекст изменился; прежний кэш оставлен");cancelled(); // commit linearization: old slot remains until this exact manifest write
    if(!store.compare_exchange_setting(source_manifest_key,expected,Json({{"v",1},{"slot",slot},{"fetched_at",cache.fetched_at},{"chunks",index},{"rows",cache.rows.size()},{"source_states",true},{"revision",nonce}}).dump()))throw std::runtime_error("Кэш источников изменился; публикация отменена");
    // The previous slot no longer participates in recovery. Clear old encrypted values only after commit.
    for(std::size_t i=0;i<previous.chunks;++i){try{store.set(source_chunk_key(previous.slot,i),"");}catch(...){break;}}if(previous.source_states)try{store.set(source_state_key(previous.slot),"");}catch(...){}
}

namespace {
constexpr auto guide_manifest_key="iptv-epg-manifest-v1";
constexpr std::size_t guide_chunk_budget=400*1024,guide_chunk_limit=40,guide_row_limit=15000;
struct GuideManifest {std::string slot="b";std::size_t chunks=0,rows=0;bool present=false;};
GuideManifest guide_manifest(const Store& store){
    auto raw=store.get(guide_manifest_key);if(raw.empty())return {};
    auto j=Json::parse(raw);if(!j.is_object()||j.value("v",0)!=1)throw std::runtime_error("Кэш EPG повреждён");
    GuideManifest m{j.at("slot").get<std::string>(),j.at("chunks").get<std::size_t>(),j.at("rows").get<std::size_t>(),true};
    if((m.slot!="a"&&m.slot!="b")||m.chunks>guide_chunk_limit||m.rows>guide_row_limit||(!m.chunks&&m.rows))throw std::runtime_error("Кэш EPG повреждён");
    return m;
}
std::string guide_chunk_key(const std::string& slot,std::size_t index){return "iptv-epg-dpapi-v1-"+slot+"-"+std::to_string(index);}
std::string guide_meta_key(const std::string& slot){return "iptv-epg-meta-dpapi-v1-"+slot;}
void validate_guide_metadata(const GuideCache& cache){
    if(cache.updated_at.empty()||cache.updated_at.size()>40||cache.source_url.size()>4096||cache.guide.skipped>1000000)throw std::runtime_error("Некорректные метаданные EPG");
    if(!cache.source_url.empty()&&(!Url::parse(cache.source_url).secure()||cache.source_url.find('#')!=std::string::npos))throw std::runtime_error("EPG требует HTTPS");
}
}
GuideCache load_guide_cache(const Store& store){
    auto m=guide_manifest(store);if(!m.present)return {};
    auto meta=read_protected_setting(store,guide_meta_key(m.slot));if(!meta.is_object())throw std::runtime_error("Кэш EPG повреждён");
    GuideCache cache;cache.source_url=meta.at("source").get<std::string>();cache.updated_at=meta.at("updated").get<std::string>();cache.guide.skipped=meta.at("skipped").get<std::size_t>();validate_guide_metadata(cache);cache.guide.programs.reserve(m.rows);
    for(std::size_t i=0;i<m.chunks;++i){auto chunk=read_protected_setting(store,guide_chunk_key(m.slot,i));if(!chunk.is_array()||chunk.empty()||cache.guide.programs.size()+chunk.size()>m.rows)throw std::runtime_error("Кэш EPG повреждён");for(const auto& row:chunk)cache.guide.programs.push_back(tv_program_from_json(row));}
    if(cache.guide.programs.size()!=m.rows)throw std::runtime_error("Неполный кэш EPG");return cache;
}
void save_guide_cache(Store& store,const GuideCache& cache){
    if(store.readonly()||cache.guide.programs.size()>guide_row_limit)throw std::runtime_error("Недопустимый кэш EPG");validate_guide_metadata(cache);
    auto previous=guide_manifest(store);auto slot=previous.slot=="a"?"b":"a";Json chunk=Json::array();std::size_t bytes=2,index=0;
    auto flush=[&]{if(chunk.empty())return;if(index>=guide_chunk_limit)throw std::runtime_error("EPG превышает лимит хранилища");write_protected_setting(store,guide_chunk_key(slot,index++),chunk);chunk=Json::array();bytes=2;};
    for(const auto& row:cache.guide.programs){auto j=tv_program_json(row);auto size=j.dump().size()+1;if(bytes+size>guide_chunk_budget)flush();bytes+=size;chunk.push_back(std::move(j));}
    flush();write_protected_setting(store,guide_meta_key(slot),Json({{"source",cache.source_url},{"updated",cache.updated_at},{"skipped",cache.guide.skipped}}));
    store.set(guide_manifest_key,Json({{"v",1},{"slot",slot},{"rows",cache.guide.programs.size()},{"chunks",index}}).dump());
    if(previous.present){try{store.set(guide_meta_key(previous.slot),"");for(std::size_t i=0;i<previous.chunks;++i)store.set(guide_chunk_key(previous.slot,i),"");}catch(...){}}
}

Json install_dns_registry(const std::filesystem::path& target,const std::string& body,std::stop_token stop){
    if(body.empty()||body.size()>128*1024)throw std::runtime_error("Реестр DNS превышает допустимый размер");
    auto parsed=Json::parse(body);validate_dns_registry(parsed);
    if(stop.stop_requested())throw std::runtime_error("Обновление отменено");
    // The same Modules registry is consumed by the GUI and the elevated route host.
    DWORD dir=GetFileAttributesW(target.parent_path().c_str()),file=GetFileAttributesW(target.c_str());
    if(dir==INVALID_FILE_ATTRIBUTES||!(dir&FILE_ATTRIBUTE_DIRECTORY)||(dir&FILE_ATTRIBUTE_REPARSE_POINT)||file==INVALID_FILE_ATTRIBUTES||(file&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))throw std::runtime_error("Каталог реестра недоступен");
    auto temp=target;temp+=L".new-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HANDLE handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE)fail("Не удалось создать временный реестр");
    DWORD written=0;bool ok=WriteFile(handle,body.data(),static_cast<DWORD>(body.size()),&written,nullptr)&&written==body.size()&&FlushFileBuffers(handle);
    CloseHandle(handle);
    if(!ok||stop.stop_requested()){DeleteFileW(temp.c_str());throw std::runtime_error("Новый реестр не сохранён; прежний оставлен без изменений");}
    if(!MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){DeleteFileW(temp.c_str());throw std::runtime_error("Не удалось заменить реестр; прежний оставлен без изменений");}
    return parsed;
}

Json refresh_dns_registry(const std::filesystem::path& target,std::stop_token stop){
    constexpr auto url="https://raw.githubusercontent.com/mallstorm/OmniChat-DNS-Registry/main/dns-registry.json";
    return install_dns_registry(target,download_body(url,stop),stop);
}

}
