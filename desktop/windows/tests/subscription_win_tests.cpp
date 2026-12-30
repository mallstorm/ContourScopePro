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
            auto second=download_source_conditional(argv[1],"http",first.validators);if(!second.unchanged||!second.plan.uris.empty()||second.validators.etag!=first.validators.etag)throw std::runtime_error("HTTP304 source revalidation not confirmed");
            auto digest=[](const std::string& value){return scanner_scope_digest(value);};
            auto definition=incremental_source_definition(digest("owned-registry-v1"),"owned",argv[1],"http",digest);
            auto validators=incremental_source_validators(first.validators.etag,first.validators.last_modified,digest);
            std::vector<std::string> ids;for(const auto& uri:first.plan.uris)ids.push_back(profile_id(GatewayProfile::parse(uri)));
            auto prior=incremental_source_membership(definition,validators,ids,true,false,digest);
            // Recompute the same exact canonical membership from an independently reopened
            // owned encrypted cache; 304 itself has no body or new candidate evidence.
            struct Temp{std::filesystem::path dir=std::filesystem::temp_directory_path()/(L"contour-owned-304-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));~Temp(){std::error_code ec;std::filesystem::remove_all(dir,ec);}} temp;
            SourceCache cache{"2026-12-30T00:00:00Z",{}};
            for(const auto& uri:first.plan.uris)cache.rows.push_back({uri,"Owned HTTPS fixture","owned"});
            {Store store(temp.dir);save_source_cache(store,cache);}
            std::vector<std::string> reopened_ids;{Store store(temp.dir,true);auto reopened=load_source_cache(store);for(const auto& row:reopened.rows)reopened_ids.push_back(profile_id(GatewayProfile::parse(row.uri)));}
            auto recomputed=incremental_source_membership(definition,validators,std::move(reopened_ids),true,false,digest);
            if(!prior||!recomputed||!incremental_source_304(*prior,*recomputed,validators,second.unchanged,false))throw std::runtime_error("Actual owned 304 incremental membership receipt missing");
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
