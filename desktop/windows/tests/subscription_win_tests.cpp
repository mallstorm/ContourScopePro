#include "contour/subscription_win.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=3)return 2;
    const bool source=std::string(argv[2])=="source";const bool expect=source||std::string(argv[2])=="success";
    try{auto p=source?download_source_list(argv[1],"http"):download_subscription(argv[1]);if(!expect){std::cerr<<"Unexpected acceptance\n";return 1;}
        if(p.uris.size()!=2||p.duplicates!=1||p.invalid!=1){std::cerr<<"Unexpected import counts\n";return 1;}
        std::cout<<"PASS trusted HTTPS subscription and counts\n";return 0;
    }catch(const std::exception& e){if(expect){std::cerr<<e.what()<<"\n";return 1;}std::cout<<"Rejected as required: "<<e.what()<<"\n";return 0;}
}
