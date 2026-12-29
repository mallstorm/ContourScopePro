#pragma once
#include "dns_health.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <stdexcept>
namespace contour {
struct DnsAvailabilitySample {std::string transport,endpoint;std::vector<DnsHealth> attempts;};
struct DnsAvailabilityProvider {std::string id;std::vector<DnsAvailabilitySample> transports;};
enum class DnsAvailabilityEvidence {unknown,usable,responded,repeat_failure};
// The caller supplies the owned or production transport; never substitute a transport, and only repeat a nonresponse.
inline bool observe_dns_availability(DnsAvailabilityProvider& provider,const std::function<DnsHealth(const DnsAvailabilitySample&,const std::string&)>& probe,const std::function<bool()>& unchanged,const std::array<std::string,2>& names={"example.com","example.net"}){
    for(auto& transport:provider.transports){transport.attempts.clear();for(const auto& name:names){if(!unchanged())return false;DnsHealth result;try{result=probe(transport,name);}catch(...){}transport.attempts.push_back(result);if(result.state==DnsHealthState::cancelled)return false;if(result.valid_resolver_reply)break;}}
    return unchanged();
}
inline DnsAvailabilityEvidence dns_health_evidence(const DnsAvailabilitySample& sample){
    if(sample.attempts.empty()||sample.attempts.size()>2)return DnsAvailabilityEvidence::unknown;
    bool valid=false,usable=false,failures=sample.attempts.size()==2;
    for(const auto& attempt:sample.attempts){
        if(attempt.state==DnsHealthState::cancelled)return DnsAvailabilityEvidence::unknown;
        valid|=attempt.valid_resolver_reply;usable|=attempt.valid_resolver_reply&&(attempt.state==DnsHealthState::answered||attempt.state==DnsHealthState::no_address);
        // Local sing-box SERVFAIL can hide either upstream SERVFAIL or transport/local failure.
        // Do not automatically classify it as a dead provider.
        failures&=attempt.request_attempted&&attempt.upstream_nonresponse&&attempt.http_code==0&&!attempt.valid_resolver_reply&&attempt.state==DnsHealthState::transport_error;
    }
    if(usable)return DnsAvailabilityEvidence::usable;if(valid)return DnsAvailabilityEvidence::responded;
    return failures?DnsAvailabilityEvidence::repeat_failure:DnsAvailabilityEvidence::unknown;
}
inline bool dns_provider_quarantine(const DnsAvailabilityProvider& provider,bool controlled){
    return controlled&&!provider.transports.empty()&&std::all_of(provider.transports.begin(),provider.transports.end(),[](const auto& t){return dns_health_evidence(t)==DnsAvailabilityEvidence::repeat_failure;});
}
inline Json dns_endpoint_signature(const DnsAvailabilityProvider& provider){
    Json signature=Json::object();for(const auto& t:provider.transports)signature[t.transport]=t.endpoint;return signature;
}
inline Json fresh_dns_ledger(){return {{"version",1},{"ratings",Json::array()},{"quarantine",Json::array()}};}
inline void validate_dns_ledger(const Json& ledger){
    if(!ledger.is_object()||ledger.value("version",0)!=1||!ledger.at("ratings").is_array()||!ledger.at("quarantine").is_array()||ledger["ratings"].size()>384||ledger["quarantine"].size()>128)throw std::runtime_error("Invalid protected DNS health ledger");
    auto safe=[](const Json& row,const char* key,std::size_t max){return row.contains(key)&&row.at(key).is_string()&&!row.at(key).get_ref<const std::string&>().empty()&&row.at(key).get_ref<const std::string&>().size()<=max;};
    for(const auto& r:ledger["ratings"]){if(!r.is_object()||!safe(r,"network",64)||!safe(r,"id",80)||!safe(r,"transport",3)||!safe(r,"endpoint",1024)||!safe(r,"at",32)||!r.contains("samples")||!r["samples"].is_array()||r["samples"].empty()||r["samples"].size()>20)throw std::runtime_error("Invalid DNS rating row");
        for(const auto& sample:r["samples"])if(!sample.is_object()||!sample.at("usable").is_boolean()||!sample.at("ms").is_number_integer()||sample.at("ms").get<long long>()<0||sample.at("ms").get<long long>()>60000)throw std::runtime_error("Invalid DNS rating sample");}
    for(const auto& r:ledger["quarantine"])if(!r.is_object()||!safe(r,"network",8192)||!safe(r,"id",80)||!safe(r,"at",32)||!r.at("endpoints").is_object()||r["endpoints"].empty()||r["endpoints"].size()>3)throw std::runtime_error("Invalid DNS quarantine row");
}
inline bool dns_quarantined(const Json& ledger,const std::string& network,const std::string& id,const Json& endpoints){
    if(network.empty()||!ledger.is_object())return false;for(const auto& r:ledger.at("quarantine"))if(r["network"]==network&&r["id"]==id&&r["endpoints"]==endpoints)return true;return false;
}
inline void clear_dns_quarantine(Json& ledger,const std::string& network,const std::string& id){
    auto& rows=ledger["quarantine"];for(auto it=rows.begin();it!=rows.end();)if((*it)["network"]==network&&(*it)["id"]==id)it=rows.erase(it);else ++it;
}
inline void record_dns_availability(Json& ledger,const std::string& network,const std::vector<DnsAvailabilityProvider>& providers,bool controlled,const std::string& at){
    if(!controlled||network.empty()||network.size()>64||at.empty()||at.size()>32)return;
    validate_dns_ledger(ledger);
    auto& ratings=ledger["ratings"];auto& quarantine=ledger["quarantine"];
    for(const auto& provider:providers){
        for(const auto& attempt:provider.transports){const auto evidence=dns_health_evidence(attempt);
            if(evidence==DnsAvailabilityEvidence::unknown)continue;
            auto it=std::find_if(ratings.begin(),ratings.end(),[&](const Json& r){return r["network"]==network&&r["id"]==provider.id&&r["transport"]==attempt.transport&&r["endpoint"]==attempt.endpoint;});
            Json row=it==ratings.end()?Json{{"network",network},{"id",provider.id},{"transport",attempt.transport},{"endpoint",attempt.endpoint},{"samples",Json::array()}}:*it;
            if(it!=ratings.end())ratings.erase(it);row["at"]=at;auto& samples=row["samples"];
            // Each actual eligible request is one observation. No unseen or canceled result enters a score.
            for(const auto& health:attempt.attempts){if(!health.request_attempted||health.state==DnsHealthState::cancelled||(!health.valid_resolver_reply&&!(health.upstream_nonresponse&&health.http_code==0&&health.state==DnsHealthState::transport_error)))continue;
                const bool usable=health.valid_resolver_reply&&(health.state==DnsHealthState::answered||health.state==DnsHealthState::no_address);samples.push_back({{"usable",usable},{"ms",std::clamp<long long>(health.latency_ms,0,60000)}});if(samples.size()>20)samples.erase(samples.begin());}
            if(!samples.empty())ratings.push_back(std::move(row));while(ratings.size()>384)ratings.erase(ratings.begin());
        }
        if(dns_provider_quarantine(provider,true)){
            clear_dns_quarantine(ledger,network,provider.id);quarantine.push_back({{"network",network},{"id",provider.id},{"endpoints",dns_endpoint_signature(provider)},{"at",at}});while(quarantine.size()>128)quarantine.erase(quarantine.begin());
        }else if(std::any_of(provider.transports.begin(),provider.transports.end(),[](const auto& t){auto e=dns_health_evidence(t);return e==DnsAvailabilityEvidence::usable||e==DnsAvailabilityEvidence::responded;}))clear_dns_quarantine(ledger,network,provider.id);
    }
    while(ledger.dump().size()>850000&&!ratings.empty())ratings.erase(ratings.begin());
    while(ledger.dump().size()>850000&&!quarantine.empty())quarantine.erase(quarantine.begin());
    validate_dns_ledger(ledger);
}
struct DnsMeasuredRating {unsigned usable=0,total=0;long long median_ms=-1;std::string at;};
inline DnsMeasuredRating dns_measured_rating(const Json& ledger,const std::string& network,const std::string& id,const std::string& transport,const std::string& endpoint){
    if(network.empty()||!ledger.is_object())return {};for(const auto& r:ledger.at("ratings"))if(r["network"]==network&&r["id"]==id&&r["transport"]==transport&&r["endpoint"]==endpoint){DnsMeasuredRating out;out.at=r["at"];std::vector<long long> latency;for(const auto& s:r["samples"]){++out.total;if(s["usable"].get<bool>()){++out.usable;latency.push_back(s["ms"].get<long long>());}}if(!latency.empty()){std::sort(latency.begin(),latency.end());out.median_ms=latency[latency.size()/2];}return out;}return {};
}
}
