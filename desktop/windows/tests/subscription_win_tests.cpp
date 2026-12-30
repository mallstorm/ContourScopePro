#include "contour/subscription_win.hpp"
#include "contour/profiles_win.hpp"
#include "contour/scanner_rating_win.hpp"
#include <iostream>
#include <filesystem>
#include <windows.h>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=3)return 2;
    const std::string mode=argv[2];
    if(mode=="source-conditional"){
        try{auto first=download_source_conditional(argv[1],"http",{});if(first.unchanged||first.plan.uris.size()!=1||first.validators.etag!="\"owned-v1\""||first.validators.last_modified.empty())throw std::runtime_error("Initial source validator receipt missing");
            auto digest=[](const std::string& value){return scanner_scope_digest(value);};
            auto definition=incremental_source_definition(digest("owned-registry-v1"),"owned",argv[1],"http",digest);
            auto validators=incremental_source_validators(first.validators.etag,first.validators.last_modified,digest);
            std::vector<std::string> ids;for(const auto& uri:first.plan.uris)ids.push_back(profile_id(GatewayProfile::parse(uri)));
            auto prior=incremental_source_membership(definition,validators,ids,true,false,digest);
            // Recompute the same exact canonical membership from an independently reopened
            // owned encrypted cache; 304 itself has no body or new candidate evidence.
            struct Temp{std::filesystem::path dir=std::filesystem::temp_directory_path()/(L"contour-owned-304-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));~Temp(){std::error_code ec;std::filesystem::remove_all(dir,ec);}} temp;
            SourceCache cache{"2026-12-30T00:00:00Z",{}};
            for(const auto& uri:first.plan.uris){SourceCacheRow row{uri,"Owned HTTPS fixture","owned"};row.source_ids={"owned"};cache.rows.push_back(std::move(row));}
            auto& meta=cache.source_states["owned"];meta={{"url",argv[1]},{"protocol","http"},{"complete",true},{"count",cache.rows.size()},{"etag",first.validators.etag},{"last_modified",first.validators.last_modified}};
            auto recorded=source_state_record_membership(meta,definition,ids,true,false,digest);
            if(!recorded||!prior||recorded->membership()!=*prior)throw std::runtime_error("Complete source metadata missing");
            {Store store(temp.dir);save_source_cache(store,cache);}
            SourceCache reopened;{Store store(temp.dir,true);reopened=load_source_cache(store);}
            auto recomputed=source_cache_reopen_membership(reopened,"owned",definition,digest);
            if(!recomputed||recomputed->membership()!=*prior)throw std::runtime_error("Independent protected source membership missing");
            const auto& state=reopened.source_states.at("owned");SourceFetchValidators sent{state.at("etag").get<std::string>(),state.at("last_modified").get<std::string>()};
            auto second=download_source_conditional(argv[1],"http",sent);if(!second.unchanged||!second.plan.uris.empty()||second.validators.etag!=first.validators.etag)throw std::runtime_error("HTTP304 source revalidation not confirmed");
            if(!incremental_source_304(*prior,recomputed->membership(),incremental_source_validators(sent.etag,sent.last_modified,digest),second.unchanged,false))throw std::runtime_error("Actual owned 304 incremental membership receipt missing");
            auto changed=reopened;changed.rows[0].uri="http://127.0.0.1:29999";
            if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Same count changed canonical row authorized");
            changed=reopened;changed.rows[0].source_ids={"owned","owned"};if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Duplicate source link authorized");
            changed=reopened;changed.rows[0].source_ids.clear();if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Legacy primary source ID authorized");
            changed=reopened;changed.source_states["owned"]["etag"]="\"other\"";if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Changed validator authorized");
            changed=reopened;changed.source_states["owned"].erase("incremental_membership");if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Legacy metadata authorized");
            changed=reopened;changed.source_states["owned"]["incremental_membership"]["v"]=1.0;if(source_cache_reopen_membership(changed,"owned",definition,digest))throw std::runtime_error("Malformed metadata authorized");
            if(source_cache_reopen_membership(reopened,"owned",digest("changed definition"),digest))throw std::runtime_error("Changed definition authorized");
            {Store store(temp.dir);auto manifest=store.get("source-cache-manifest-v1");auto slot=Json::parse(manifest).at("slot").get<std::string>();auto old_meta=store.get("source-cache-meta-dpapi-v2-"+slot);auto old_chunk=store.get("source-cache-dpapi-v1-"+slot+"-0");
                std::stop_source cancelled;cancelled.request_stop();bool refused=false;try{save_source_cache(store,changed,cancelled.get_token());}catch(...){refused=true;}
                if(!refused||store.get("source-cache-manifest-v1")!=manifest||store.get("source-cache-meta-dpapi-v2-"+slot)!=old_meta||store.get("source-cache-dpapi-v1-"+slot+"-0")!=old_chunk||!source_cache_reopen_membership(load_source_cache(store),"owned",definition,digest))throw std::runtime_error("Cancelled save altered prior exact cache");}
            std::cout<<"PASS protected source metadata reopened, exact validator sent, same-count changed row/legacy/duplicate/invalid metadata denied, cancelled manifest unchanged\\n";
            auto wrong=incremental_source_membership(definition,validators,{digest("wrong-owned-id")},true,false,digest);
            if(!wrong||incremental_source_304(*prior,*wrong,validators,second.unchanged,false))throw std::runtime_error("Actual 304 cannot authorize changed membership");
            std::cout<<"PASS actual owned HTTPS 304 exact independently reconstructed canonical source membership, changed membership refused\n";
            auto invalid=download_source_conditional(argv[1],"http",{"bad\r\nX-Injected:yes",""});if(invalid.unchanged||invalid.plan.uris.size()!=1)throw std::runtime_error("Invalid conditional header was accepted");
            std::cout<<"PASS owned HTTPS source conditional ETag/Last-Modified, 304 and header injection rejected\n";return 0;
        }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
    }
    if(mode=="iptv"||mode=="iptv-reject"){
        try{auto p=download_iptv_playlist(argv[1]);if(mode!="iptv"||p.channels.size()!=1||p.channels[0].name!="Local test"||p.channels[0].id!="test"||p.channels[0].url!="https://example.test/live?token=test-fixture"){std::cerr<<"Invalid IPTV result\n";return 1;}std::cout<<"PASS trusted HTTPS IPTV import\n";return 0;}
        catch(const std::exception& e){if(mode=="iptv-reject"){std::cout<<"Rejected IPTV as required\n";return 0;}std::cerr<<e.what()<<"\n";return 1;}
    }
    const bool source=std::string(argv[2])=="source";const bool expect=source||std::string(argv[2])=="success";
    try{auto p=source?download_source_list(argv[1],"http"):download_subscription(argv[1]);if(!expect){std::cerr<<"Unexpected acceptance\n";return 1;}
        if(p.uris.size()!=2||p.duplicates!=1||p.invalid!=1){std::cerr<<"Unexpected import counts\n";return 1;}
        std::cout<<"PASS trusted HTTPS subscription and counts\n";return 0;
    }catch(const std::exception& e){if(expect){std::cerr<<e.what()<<"\n";return 1;}std::cout<<"Rejected as required: "<<e.what()<<"\n";return 0;}
}
