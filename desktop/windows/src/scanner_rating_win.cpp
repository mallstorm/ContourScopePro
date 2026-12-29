#include "contour/scanner_rating_win.hpp"
#include "contour/protected_settings.hpp"
#include "contour/lan_win.hpp"
#include "contour/platform.hpp"
#include "sha256_bytes_win.hpp"
#include <set>
#include <stdexcept>
#include <mutex>
namespace contour {
namespace {
// Serialize bucket read-modify-write and snapshots across both worker lanes and same-session app instances.
struct RatingLock{HANDLE h=nullptr;bool held=false;explicit RatingLock(std::stop_token stop={}){h=CreateMutexW(nullptr,FALSE,L"Local\\ContourScopePro.ScannerRating.v1");if(!h)throw std::runtime_error("Scanner rating mutex unavailable");for(unsigned n=0;n<1200&&!stop.stop_requested();++n){const auto wait=WaitForSingleObject(h,50);if(wait==WAIT_OBJECT_0||wait==WAIT_ABANDONED){held=true;break;}if(wait!=WAIT_TIMEOUT)break;}if(!held){CloseHandle(h);h=nullptr;throw std::runtime_error("Scanner rating mutex timeout or cancellation");}}~RatingLock(){if(held)ReleaseMutex(h);if(h)CloseHandle(h);}};
bool hash(const std::string& value){return value.size()==64&&std::all_of(value.begin(),value.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
std::string bucket(const std::string& id){if(!hash(id))throw std::invalid_argument("Invalid scanner profile identity");return "scanner-rating-v1-"+id.substr(0,2);}
Json read_bucket(const Store& store,const std::string& key){
    auto rows=read_protected_setting(store,key);if(!rows.is_array()||rows.size()>1024)throw std::runtime_error("Invalid scanner rating bucket");
    std::set<std::string> identities;for(const auto& r:rows){const auto id=r.at("id").get<std::string>(),net=r.at("network").get<std::string>(),criterion=r.at("criteria").get<std::string>(),stamp=r.at("at").get<std::string>();if(!hash(id)||bucket(id)!=key||!hash(net)||!hash(criterion)||stamp.empty()||stamp.size()>32||!identities.insert(id+net+criterion).second||!r.at("samples").is_array()||r["samples"].empty()||r["samples"].size()>20)throw std::runtime_error("Invalid scanner rating row");
        for(const auto& ms:r["samples"])if(!ms.is_number_integer()||ms.get<long long>()< -1||ms.get<long long>()>60000)throw std::runtime_error("Invalid scanner observation");
    }return rows;
}
ScannerRatingSummary summarize(const Json& row){ScannerRatingSummary out;out.at=row.at("at");std::vector<long long> elapsed;for(const auto& n:row.at("samples")){auto ms=n.get<long long>();++out.checks;out.last_success=ms>=0;if(ms>=0){++out.successes;elapsed.push_back(ms);}}if(!elapsed.empty()){std::sort(elapsed.begin(),elapsed.end());out.median_ms=elapsed[elapsed.size()/2];}return out;}
}
bool ScannerRatingScope::valid()const{return hash(network)&&hash(criteria);}
std::string scanner_scope_digest(const std::string& value){if(value.empty())return {};std::array<unsigned char,32> digest{};if(!sha256_bytes_win(value,digest))return {};std::string id;for(auto x:digest){id+="0123456789abcdef"[x>>4];id+="0123456789abcdef"[x&15];}return id;}
std::string scanner_observed_network(){
    try{auto scopes=local_lan_scopes();std::string key;std::set<unsigned> selected;for(const auto& scope:scopes)if(scope.egress||scope.gateway){selected.insert(scope.interface_index);key+=scope.name+"|"+scope.source+"/"+std::to_string(scope.prefix)+"|"+std::to_string(scope.interface_index)+"|"+std::to_string(scope.default_metric)+"|"+(scope.egress?"egress":"other")+";";}if(key.empty())return {};std::vector<std::string> network;for(const auto& adapter:local_adapters())if(adapter.up&&selected.contains(adapter.index))network.push_back(std::to_string(adapter.index)+"|"+adapter.dns+"|"+adapter.gateway);std::sort(network.begin(),network.end());for(const auto& value:network)key+=value+";";return scanner_scope_digest(key);}catch(...){return {};}
}
std::string scanner_source_criteria(){return scanner_scope_digest("scanner-source-https-v1|https://www.gstatic.com/generate_204|https://cp.cloudflare.com/generate_204|204|tcp-preflight-v1");}
std::string scanner_saved_criteria(const Url& target,int expected){if(!target.secure()||expected<100||expected>599)return {};return scanner_scope_digest("scanner-saved-https-v1|"+target.string()+"|"+std::to_string(expected));}
ScannerRatingMap load_scanner_ratings(const Store& store,const ScannerRatingScope& scope,const std::vector<std::string>& ids,std::stop_token stop){
    ScannerRatingMap result;if(!scope.valid()||stop.stop_requested())return result;RatingLock lock(stop);std::set<std::string> keys,requested;
    if(ids.empty()){constexpr char h[]="0123456789abcdef";for(unsigned i=0;i<256;++i)keys.insert(std::string("scanner-rating-v1-")+h[i>>4]+h[i&15]);}
    else for(const auto& id:ids){keys.insert(bucket(id));requested.insert(id);}
    for(const auto& key:keys){if(stop.stop_requested())return {};for(const auto& row:read_bucket(store,key))if(row["network"]==scope.network&&row["criteria"]==scope.criteria){auto id=row["id"].get<std::string>();if(ids.empty()||requested.contains(id))result.emplace(id,summarize(row));}}return result;
}
ScannerRatingSave save_scanner_ratings(Store& store,const ScannerRatingScope& scope,const std::vector<ScannerRatingUpdate>& updates){
    if(!scope.valid()||store.readonly()||updates.size()>60000)throw std::invalid_argument("Invalid scanner rating scope or batch");std::map<std::string,std::vector<const ScannerRatingUpdate*>> groups;
    for(const auto& u:updates){if(u.latency_ms< -1||u.latency_ms>60000||u.at.empty()||u.at.size()>32)throw std::invalid_argument("Invalid scanner rating update");groups[bucket(u.profile)].push_back(&u);}
    ScannerRatingSave result;RatingLock lock;for(const auto& [key,list]:groups)try{auto rows=read_bucket(store,key);
        for(auto* update:list){auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r["id"]==update->profile&&r["network"]==scope.network&&r["criteria"]==scope.criteria;});
            Json row=it==rows.end()?Json{{"id",update->profile},{"network",scope.network},{"criteria",scope.criteria},{"samples",Json::array()}}:*it;if(it!=rows.end())rows.erase(it);
            row["at"]=update->at;auto& samples=row["samples"];samples.push_back(update->latency_ms);if(samples.size()>20)samples.erase(samples.begin());rows.push_back(std::move(row));while(rows.size()>1024)rows.erase(rows.begin());
        }write_protected_setting(store,key,rows);result.saved+=list.size();
    }catch(...){result.failed+=list.size();}return result;
}
}
