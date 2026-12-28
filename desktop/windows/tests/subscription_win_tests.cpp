#include "contour/subscription_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=3)return 2;
    const std::string mode=argv[2];
    if(mode=="source-conditional"){
        try{auto first=download_source_conditional(argv[1],"http",{});if(first.unchanged||first.plan.uris.size()!=1||first.validators.etag!="\"owned-v1\""||first.validators.last_modified.empty())throw std::runtime_error("Initial source validator receipt missing");
            auto second=download_source_conditional(argv[1],"http",first.validators);if(!second.unchanged||!second.plan.uris.empty()||second.validators.etag!=first.validators.etag)throw std::runtime_error("HTTP304 source revalidation not confirmed");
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
