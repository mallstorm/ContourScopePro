#include "contour/import.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
namespace contour {
namespace {
std::string text(const Json& row,const char* key,const std::string& fallback={},std::size_t limit=4096) {
    if(!row.contains(key))return fallback;
    if(!row[key].is_string())throw std::invalid_argument(std::string("Expected string: ")+key);
    auto s=row[key].get<std::string>();
    if(s.size()>limit||std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;}))throw std::invalid_argument(std::string("Invalid text: ")+key);
    return trim(s);
}
std::int64_t number(const Json& row,const char* key,std::int64_t fallback,std::int64_t high) {
    if(!row.contains(key))return fallback;
    if(!row[key].is_number_integer()||(row[key].is_number_unsigned()&&row[key].get<std::uint64_t>()>static_cast<std::uint64_t>(high)))
        throw std::invalid_argument(std::string("Expected bounded integer: ")+key);
    auto value=row[key].get<std::int64_t>();if(value<0||value>high)throw std::invalid_argument(std::string("Integer out of range: ")+key);
    return value;
}
bool flag(const Json& row,const char* key) {
    if(!row.contains(key))return false;if(!row[key].is_boolean())throw std::invalid_argument(std::string("Expected boolean: ")+key);return row[key].get<bool>();
}
std::string safe_target(std::string value) {
    if(value.find("://")!=std::string::npos) {
        auto start=value.find("://")+3;auto end=value.find_first_of("/?#",start);auto at=value.find('@',start);
        if(at!=std::string::npos&&(end==std::string::npos||at<end))value.erase(start,at-start+1);
        try{return Url::parse(value).origin()+"/";}catch(...){return "[target omitted]";}
    }
    try {if(value.find(':')!=std::string::npos){auto n=Subnet6::parse(value);return Subnet6::text(n.network)+"/"+std::to_string(n.prefix);}return Subnet4::parse(value).cidr();}catch(...){}
    if(value.find('.')!=std::string::npos&&std::all_of(value.begin(),value.end(),[](unsigned char c){return std::isalnum(c)||c=='.'||c=='-';}))return value;
    return "[target omitted]";
}
std::string safe_name(std::string value) {
    auto lower=value;std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    if(value.empty()||value.find("://")!=std::string::npos)return "Проект Android";
    for(auto token:{"password","token=","secret","bearer ","authorization","api_key"})if(lower.find(token)!=std::string::npos)return "Проект Android";
    return value;
}
std::string timestamp(std::int64_t ms) {
    if(ms==0)return "unknown (Android import)";
    auto time=static_cast<std::time_t>(ms/1000);std::tm tm{};
#ifdef _WIN32
    if(gmtime_s(&tm,&time))throw std::invalid_argument("Invalid Android timestamp");
#else
    if(!gmtime_r(&time,&tm))throw std::invalid_argument("Invalid Android timestamp");
#endif
    std::ostringstream out;out<<std::put_time(&tm,"%Y-%m-%dT%H:%M:%SZ");return out.str();
}
}
Json sanitize_project_metadata_export(const std::string& name,const Json& imported){
    auto safe=safe_name(name);if(safe=="Проект Android"&&name!=safe)safe="Проект";auto lower=name;std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char ch){return static_cast<char>(std::tolower(ch));});
    for(const auto token:{"sk-","ghp_","gho_","github_pat_","-----begin","api-key","пароль","токен"})if(lower.find(token)!=std::string::npos)safe="Проект";
    if(name.size()>=32&&std::all_of(name.begin(),name.end(),[](unsigned char ch){return std::isalnum(ch)||ch=='_'||ch=='-';}))safe="Проект";
    Json result={{"name",safe}};
    if(imported.is_object()){
        auto type=imported.value("type",std::string("IMPORTED"));const std::set<std::string> types={"SEO","IP","TV","RADIO","NET","DISH","SATELLITE","IMPORTED"};if(!types.contains(type))type="IMPORTED";result["type"]=type;
        auto target=safe_target(text(imported,"target"));
        try{auto host=Url::parse(target).host;if(host.ends_with("."))host.pop_back();if(host=="onion"||host=="i2p"||host.ends_with(".onion")||host.ends_with(".i2p"))target="[target omitted]";}catch(...){auto host=target;std::transform(host.begin(),host.end(),host.begin(),[](unsigned char ch){return static_cast<char>(std::tolower(ch));});if(host.ends_with("."))host.pop_back();if(host=="onion"||host=="i2p"||host.ends_with(".onion")||host.ends_with(".i2p"))target="[target omitted]";}
        result["target"]=target;const auto updated=number(imported,"updatedAt",0,4102444800000LL);if(updated)result["android_updated_at_ms"]=updated;
        result["pinned"]=flag(imported,"pinned");result["archived"]=flag(imported,"archived");
    }
    return result;
}
AndroidImportPlan prepare_android_import(const std::string& bytes) {
    return prepare_android_import(preview_android_backup(bytes));
}
AndroidImportPlan prepare_android_import(const ImportPreview& preview) {
    const auto& root=preview.payload;
    if(root.contains("secretsIncluded")&&(!root["secretsIncluded"].is_boolean()||root["secretsIncluded"].get<bool>()))
        throw std::invalid_argument("Restore requires secretsIncluded=false");
    AndroidImportPlan plan;plan.warnings={"Only sanitized project metadata and historical HTTP facts are imported.","Notes, tags, page bodies, headers, credentials, connection profiles, routes, preferences, TV and field data are skipped.","Existing Windows data is retained. Imported records never start a network request or map an Android package to EXE."};
    if(!root.contains("database"))return plan;
    const auto& db=root["database"];std::set<std::string> projects,reports;
    if(db.contains("projects"))for(const auto& row:db["projects"]) {
        auto name=safe_name(text(row,"name","",160));auto type=text(row,"type","SEO",32);auto target=safe_target(text(row,"target"));
        const std::set<std::string> types={"SEO","IP","TV","RADIO","NET","DISH","SATELLITE"};
        if(!types.contains(type))type="IMPORTED";
        Json safe={{"name",name},{"type",type},{"target",target},{"updatedAt",number(row,"updatedAt",0,4102444800000LL)},{"pinned",flag(row,"pinned")},{"archived",flag(row,"archived")}};
        auto key="android14-project:"+safe.dump();
        if(projects.insert(key).second)plan.projects.push_back({name,key,safe.dump()});
        if(plan.projects.size()+plan.reports.size()>5000)throw std::invalid_argument("Restore row limit: 5000");
    }
    if(db.contains("audits"))for(const auto& row:db["audits"]) {
        auto code=number(row,"httpCode",0,599);if(code>0&&code<100)throw std::invalid_argument("Invalid HTTP code");
        auto ms=number(row,"timestamp",0,4102444800000LL),duration=number(row,"durationMs",0,3600000);
        auto target=safe_target(text(row,"target"));
        Json safe={{"httpCode",code},{"timestamp",ms},{"durationMs",duration},{"target",target}};
        auto key="android14-audit:"+safe.dump();if(!reports.insert(key).second)continue;
        Report r;r.title="История Android: HTTP";r.target=target;r.started=timestamp(ms);r.finished=r.started;r.state=TaskState::completed;r.result="imported_history";r.source_key=key;
        r.route="historical / not measured by Windows";r.dns="unknown (Android history)";r.interface_name="unknown (Android history)";
        r.facts={{"Import","historical","Android v14 record; Windows did not contact the target. No current service availability is asserted.",0},
                 {"HTTP","historical","Recorded HTTP "+std::to_string(code)+"; classification: "+status_name(page_status(static_cast<int>(code))),duration}};
        plan.reports.push_back(std::move(r));
        if(plan.projects.size()+plan.reports.size()>5000)throw std::invalid_argument("Restore row limit: 5000");
    }
    return plan;
}
}
