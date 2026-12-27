#include <windows.h>
#include <zlib.h>
#include "contour/dbip_win.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc==4){
        try{auto port=static_cast<unsigned short>(std::stoul(argv[1]));std::string mode=argv[2];std::filesystem::path root=std::filesystem::absolute(argv[3]);auto target=dbip_path(root,DbIpKind::asn);
            if(mode=="download"||mode=="unchanged"){
                auto r=download_dbip_fixture(root,DbIpKind::asn,port);
                if(r.changed!=(mode=="download")||r.status.rows!=2||r.status.source!="fixture/2026-11")throw std::runtime_error("Invalid download receipt");
                auto saved=dbip_lookup(target,DbIpKind::asn,dbip_key("198.51.100.1"));if(!saved||saved->asn!=64496)throw std::runtime_error("Actual downloaded database lookup");
            }else{
                std::stop_source stop;if(mode=="cancel")stop.request_stop();bool rejected=false;try{(void)download_dbip_fixture(root,DbIpKind::asn,port,stop.get_token());}catch(...){rejected=true;}
                if(!rejected)throw std::runtime_error("Invalid transfer accepted");
                if(mode=="untrusted"){if(std::filesystem::exists(target))throw std::runtime_error("Untrusted TLS created database");}
                else{auto saved=dbip_lookup(target,DbIpKind::asn,dbip_key("198.51.100.1"));if(!saved||saved->asn!=64496)throw std::runtime_error("Failed transfer changed installed database");}
            }
            for(const auto& entry:std::filesystem::directory_iterator(root))if(entry.path().filename().wstring().find(L".stage-")!=std::wstring::npos||entry.path().filename().wstring().find(L".download-")!=std::wstring::npos)throw std::runtime_error("Temporary DB-IP file leaked");
            std::cout<<"PASS DB-IP HTTPS "<<mode<<std::endl;return 0;
        }catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
    }
    auto root=std::filesystem::temp_directory_path()/("contour-dbip-native-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));try{
    if(!std::filesystem::create_directory(root))throw std::runtime_error("Fixture folder");auto csv=root/"dbip-asn-lite-2026-12.csv.gz";
    auto write=[&](const std::string& content){auto f=gzopen_w(csv.c_str(),"wb");if(!f)throw std::runtime_error("GZIP fixture");auto n=gzwrite(f,content.data(),static_cast<unsigned>(content.size()));auto rc=gzclose(f);if(n!=static_cast<int>(content.size())||rc!=Z_OK)throw std::runtime_error("GZIP write");};
    write("198.51.100.0,198.51.100.255,64496,Owned Provider\n2001:db8::,2001:db8::ffff,64497,Owned V6\n");
    auto installed=install_dbip_file(root,DbIpKind::asn,csv);if(installed.rows!=2||installed.source!="local-file/2026-12")throw std::runtime_error("Native install receipt");
    auto target=dbip_path(root,DbIpKind::asn);auto row=dbip_lookup(target,DbIpKind::asn,dbip_key("198.51.100.1"));if(!row||row->asn!=64496)throw std::runtime_error("Native lookup");
    write("198.51.100.0,198.51.100.255,64498,New Provider\n");auto changed=install_dbip_file(root,DbIpKind::asn,csv);auto replacement=dbip_lookup(target,DbIpKind::asn,dbip_key("198.51.100.1"));if(changed.rows!=1||!replacement||replacement->asn!=64498)throw std::runtime_error("Native replace");
    {std::ofstream bad(csv,std::ios::binary|std::ios::trunc);const unsigned char bytes[]={0x1f,0x8b,0x08,0,0,0};bad.write(reinterpret_cast<const char*>(bytes),sizeof(bytes));}
    bool rejected=false;try{install_dbip_file(root,DbIpKind::asn,csv);}catch(...){rejected=true;}auto retained=dbip_lookup(target,DbIpKind::asn,dbip_key("198.51.100.1"));if(!rejected||!retained||retained->asn!=64498)throw std::runtime_error("Old dataset lost after corrupt gzip");
    write("198.51.100.0,198.51.100.255,64499,Cancelled Provider\n");std::stop_source stop;stop.request_stop();rejected=false;try{install_dbip_file(root,DbIpKind::asn,csv,stop.get_token());}catch(...){rejected=true;}if(!rejected||dbip_status(target,DbIpKind::asn,true).rows!=1)throw std::runtime_error("Cancelled import changed dataset");
    for(const auto& entry:std::filesystem::directory_iterator(root))if(entry.path().filename().wstring().find(L".stage-")!=std::wstring::npos)throw std::runtime_error("Staging leaked");
    std::filesystem::remove_all(root);std::cout<<"PASS real Windows GZIP/SQLite ASN install, atomic replace, corrupt/cancel preserves old database\n";return 0;
}catch(const std::exception& e){std::filesystem::remove_all(root);std::cerr<<e.what()<<"\n";return 1;}}
