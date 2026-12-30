#include "contour/router_profiles_win.hpp"
#include "contour/protected_settings.hpp"
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <unordered_set>
namespace contour {
namespace {
constexpr auto key="router-profile-index-dpapi-v1";
constexpr std::size_t max_profiles=32,max_encrypted_credentials=16384;
[[noreturn]] void damaged(){throw std::runtime_error("Защищённые профили роутеров повреждены или недоступны; данные не изменены.");}
[[noreturn]] void stale(){throw std::runtime_error("Список профилей изменился; повторите явный выбор.");}
[[noreturn]] void denied(){throw std::runtime_error("Сохранённый контекст роутера не подтверждён; данные входа не отправлены.");}
bool hex(std::string_view s){return !s.empty()&&std::all_of(s.begin(),s.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
std::string to_hex(const BYTE* p,std::size_t n){std::string out;out.reserve(n*2);for(std::size_t i=0;i<n;++i){out+="0123456789abcdef"[p[i]>>4];out+="0123456789abcdef"[p[i]&15];}return out;}
std::string sha(std::string_view s){if(s.size()>4*1024*1024)damaged();std::array<BYTE,32> bytes{};DWORD size=static_cast<DWORD>(bytes.size());if(!CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM,0,nullptr,reinterpret_cast<const BYTE*>(s.data()),static_cast<DWORD>(s.size()),bytes.data(),&size)||size!=bytes.size())throw std::runtime_error("SHA-256 профиля недоступен");return to_hex(bytes.data(),bytes.size());}
bool valid_pin(std::string_view s){return s.size()==52&&s.starts_with("sha256//")&&s.back()=='='&&std::all_of(s.begin()+8,s.end()-1,[](char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/';});}
bool same_scope(const RouterScopeEvidence& a,const RouterScopeEvidence& b){return a.raw_key==b.raw_key&&a.network_digest==b.network_digest&&a.loopback==b.loopback;}
bool same_identity(const RouterPinnedIdentity& a,const RouterPinnedIdentity& b){return a.kind==b.kind&&a.origin==b.origin&&a.trust==b.trust&&a.leaf_sha256==b.leaf_sha256&&a.spki_pin==b.spki_pin&&same_scope(a.scope,b.scope);}
std::string identity_material(const RouterPinnedIdentity& i){
    auto endpoint=router_endpoint(i.kind,i.origin);if(endpoint.origin.origin()!=i.origin||i.scope.raw_key.empty()||i.scope.raw_key.size()>4096||i.scope.loopback!=(endpoint.origin.host=="127.0.0.1")||!valid_pin(i.spki_pin)||router_scope_material(endpoint,i.trust,i.scope.network_digest,i.leaf_sha256).empty())damaged();
    if(i.scope.loopback&&i.scope.raw_key!="loopback-local-control")damaged();
    return Json::array({i.kind==RouterKind::routeros?"routeros":"openwrt",i.origin,i.trust,i.leaf_sha256,i.spki_pin,i.scope.raw_key,i.scope.network_digest,i.scope.loopback}).dump();
}
RouterPinnedIdentity identity_of(const Json& row){
    if(!row.is_object()||row.size()!=10)damaged();
    auto kind=row.at("kind").get<std::string>();
    if(kind!="routeros"&&kind!="openwrt")damaged();
    RouterPinnedIdentity out{kind=="routeros"?RouterKind::routeros:RouterKind::openwrt,row.at("origin").get<std::string>(),row.at("trust").get<std::string>(),row.at("leaf").get<std::string>(),row.at("spki").get<std::string>(),{row.at("scope").get<std::string>(),row.at("network").get<std::string>(),row.at("loopback").get<bool>()}};
    (void)identity_material(out);return out;
}
struct Loaded{std::optional<std::string> raw;Json doc;RouterProfileIndex metadata;};
Loaded load_index(const Store& store){
    try{
        Loaded out;out.raw=store.setting_value(key);out.metadata.revision=out.raw?sha(*out.raw):"absent";
        out.doc=out.raw?decrypt_protected_json(*out.raw):Json{{"version",1},{"profiles",Json::array()}};
        if(!out.doc.is_object()||out.doc.size()!=2||!out.doc.at("version").is_number_integer()||out.doc.at("version")!=1||!out.doc.at("profiles").is_array()||out.doc.at("profiles").size()>max_profiles)damaged();
        std::unordered_set<std::string> ids;
        for(const auto& row:out.doc.at("profiles")){auto i=identity_of(row);auto id=row.at("id").get<std::string>();const auto& blob=row.at("credential").get_ref<const std::string&>();if(id!=sha(identity_material(i))||!ids.insert(id).second||!hex(blob)||blob.size()%2||blob.size()>max_encrypted_credentials)damaged();out.metadata.profiles.push_back({std::move(id),std::move(i)});}
        return out;
    }catch(...){damaged();}
}
std::size_t find(const Loaded& loaded,const std::string& id){auto i=std::find_if(loaded.metadata.profiles.begin(),loaded.metadata.profiles.end(),[&](const auto& p){return p.id==id;});if(i==loaded.metadata.profiles.end())stale();return static_cast<std::size_t>(i-loaded.metadata.profiles.begin());}
void revision(const Loaded& loaded,const std::string& expected){if(loaded.metadata.revision!=expected)stale();}
void update(Store& store,const Loaded& loaded){if(store.readonly())throw std::runtime_error("Хранилище доступно только для чтения");if(!store.compare_exchange_setting(key,loaded.raw,encrypt_protected_json(loaded.doc)))stale();}
struct Blob {DATA_BLOB data{};~Blob(){if(data.pbData){SecureZeroMemory(data.pbData,data.cbData);LocalFree(data.pbData);}}};
struct Bytes {std::vector<BYTE> v;~Bytes(){if(!v.empty())SecureZeroMemory(v.data(),v.size());}};
DATA_BLOB entropy_for(std::string& binding){return {static_cast<DWORD>(binding.size()),reinterpret_cast<BYTE*>(binding.data())};}
std::string binding_for(const RouterProfileMetadata& m){return "Contour Router Profile credential v1\n"+m.id+"\n"+identity_material(m.identity);}
void add_length(std::vector<BYTE>& v,std::size_t n){for(unsigned i=0;i<4;++i)v.push_back(static_cast<BYTE>((n>>(i*8))&255));}
std::size_t length_at(const BYTE* p){return static_cast<std::size_t>(p[0])|(static_cast<std::size_t>(p[1])<<8)|(static_cast<std::size_t>(p[2])<<16)|(static_cast<std::size_t>(p[3])<<24);}
std::string credential_blob(const RouterProfileMetadata& m,const std::string& user,const std::string& secret){
    validate_router_credentials(user,secret);Bytes plain;plain.v.reserve(8+user.size()+secret.size());add_length(plain.v,user.size());add_length(plain.v,secret.size());plain.v.insert(plain.v.end(),user.begin(),user.end());plain.v.insert(plain.v.end(),secret.begin(),secret.end());
    auto binding=binding_for(m);auto entropy=entropy_for(binding);DATA_BLOB data{static_cast<DWORD>(plain.v.size()),plain.v.data()};Blob encrypted;
    if(!CryptProtectData(&data,L"Contour router credential", &entropy,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted.data)||!encrypted.data.cbData||encrypted.data.cbData>max_encrypted_credentials/2)throw std::runtime_error("Windows не смогла защитить данные входа роутера");
    return to_hex(encrypted.data.pbData,encrypted.data.cbData);
}
struct Credentials{std::string user,secret;~Credentials(){if(!user.empty())SecureZeroMemory(user.data(),user.size());if(!secret.empty())SecureZeroMemory(secret.data(),secret.size());}};
std::unique_ptr<Credentials> decrypt_credential(const RouterProfileMetadata& m,const std::string& encrypted){
    if(!hex(encrypted)||encrypted.size()%2||encrypted.size()>max_encrypted_credentials)damaged();
    auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};Bytes bytes;bytes.v.reserve(encrypted.size()/2);for(std::size_t i=0;i<encrypted.size();i+=2)bytes.v.push_back(static_cast<BYTE>((digit(encrypted[i])<<4)|digit(encrypted[i+1])));
    auto binding=binding_for(m);auto entropy=entropy_for(binding);DATA_BLOB input{static_cast<DWORD>(bytes.v.size()),bytes.v.data()};Blob clear;
    if(!CryptUnprotectData(&input,nullptr,&entropy,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&clear.data)||!clear.data.pbData||clear.data.cbData<8||clear.data.cbData>648)damaged();
    const auto n=length_at(clear.data.pbData),s=length_at(clear.data.pbData+4);if(n==0||n>128||s>512||8+n+s!=clear.data.cbData)damaged();
    auto result=std::make_unique<Credentials>();result->user.assign(reinterpret_cast<const char*>(clear.data.pbData+8),n);result->secret.assign(reinterpret_cast<const char*>(clear.data.pbData+8+n),s);validate_router_credentials(result->user,result->secret);return result;
}
bool approved_now(bool confirmed,const std::function<bool()>& f,std::stop_token stop){return confirmed&&f&&!stop.stop_requested()&&f();}
Json row_for(const RouterProfileMetadata& m,std::string encrypted){const auto& i=m.identity;return {{"id",m.id},{"kind",i.kind==RouterKind::routeros?"routeros":"openwrt"},{"origin",i.origin},{"trust",i.trust},{"leaf",i.leaf_sha256},{"spki",i.spki_pin},{"scope",i.scope.raw_key},{"network",i.scope.network_digest},{"loopback",i.scope.loopback},{"credential",std::move(encrypted)}};}
}
bool router_profile_trust_matches(const RouterProfileMetadata& profile,const std::string& trusted_pem) noexcept{
    try{return profile.identity.trust==(trusted_pem.empty()?std::string("system"):sha(router_ca_pem(trusted_pem)));}catch(...){return false;}
}
RouterProfileIndex saved_router_profiles(const Store& store){return load_index(store).metadata;}
RouterProfileMetadata save_router_profile(Store& store,const std::string& expected_revision,const RouterEndpoint& endpoint,const RouterScopeEvidence& approved_scope,const std::string& trusted_pem,const std::string& user,const std::string& secret,bool confirmed,std::stop_token stop,std::function<bool()> approval_current){
    if(store.readonly())throw std::runtime_error("Хранилище доступно только для чтения");
    if(!approved_now(confirmed,approval_current,stop))denied();auto loaded=load_index(store);revision(loaded,expected_revision);if(loaded.metadata.profiles.size()>=max_profiles)throw std::runtime_error("Лимит сохранённых роутеров");validate_router_credentials(user,secret);
    const auto check=[&]{return approved_now(confirmed,approval_current,stop)&&store.setting_value(key)==loaded.raw;};if(!check())denied();
    auto observed=prepare_router_identity(endpoint,trusted_pem,approved_scope,stop,check);RouterProfileMetadata m{sha(identity_material(observed)),std::move(observed)};
    if(std::any_of(loaded.metadata.profiles.begin(),loaded.metadata.profiles.end(),[&](const auto& p){return p.id==m.id;}))throw std::runtime_error("Этот точный профиль уже сохранён; удалите старый профиль явно.");
    if(!check())denied();auto encrypted=credential_blob(m,user,secret);if(!check())denied();loaded.doc["profiles"].push_back(row_for(m,std::move(encrypted)));if(!check())denied();update(store,loaded);return m;
}
Report read_saved_router_profile(const Store& store,const std::string& expected_revision,const std::string& id,const RouterScopeEvidence& approved_scope,const std::string& trusted_pem,bool confirmed,std::stop_token stop,std::function<bool()> approval_current){
    if(!approved_now(confirmed,approval_current,stop))denied();auto loaded=load_index(store);revision(loaded,expected_revision);auto index=find(loaded,id);const auto& m=loaded.metadata.profiles[index];
    if(!same_scope(m.identity.scope,approved_scope)||!router_profile_trust_matches(m,trusted_pem))denied();
    auto endpoint=router_endpoint(m.identity.kind,m.identity.origin);bool drifted=false;const auto check=[&]{if(drifted)return false;try{if(!approved_now(confirmed,approval_current,stop)||store.setting_value(key)!=loaded.raw){drifted=true;return false;}return true;}catch(...){drifted=true;return false;}};
    if(!check())denied();auto observed=prepare_router_identity(endpoint,trusted_pem,approved_scope,stop,check);if(!same_identity(m.identity,observed)||!check()||!same_scope(approved_scope,observe_router_scope(endpoint))||!check())denied();
    // Only now can the nested current-user secret be decrypted. The same-connection
    // prerequisite is independently repeated by diagnose_router on every request.
    auto credentials=decrypt_credential(m,loaded.doc.at("profiles").at(index).at("credential").get_ref<const std::string&>());if(!check()||!same_scope(approved_scope,observe_router_scope(endpoint))||!check())denied();
    return diagnose_router(endpoint,credentials->user,credentials->secret,stop,trusted_pem,approved_scope,check,m.identity);
}
void delete_router_profile(Store& store,const std::string& expected_revision,const std::string& id,bool confirmed){
    if(!confirmed)throw std::runtime_error("Удаление не подтверждено");if(store.readonly())throw std::runtime_error("Хранилище доступно только для чтения");
    auto loaded=load_index(store);revision(loaded,expected_revision);const auto index=find(loaded,id);auto& profiles=loaded.doc.at("profiles");profiles.erase(profiles.begin()+static_cast<Json::difference_type>(index));update(store,loaded);
}
}
