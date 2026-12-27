#include "contour/dav_win.hpp"
#include <windows.h>
#include <objbase.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){
    if(argc!=4)return 1;
    auto hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);if(FAILED(hr))return 1;struct Uninit{~Uninit(){CoUninitialize();}} co;
    try{
        auto need=[](bool good,const char* msg){if(!good)throw std::runtime_error(msg);};auto reject=[&](auto fn,const char* msg){bool failed=false;try{fn();}catch(...){failed=true;}need(failed,msg);};
        DavClient client(argv[1],"fixture","owned-password");auto root=client.root();std::filesystem::path dir(argv[2]);
        if(std::string(argv[3])=="reject"){reject([&]{client.list(root);},"Untrusted TLS returned list");std::cout<<"PASS WebDAV certificate rejection\n";return 0;}
        auto listing=client.list(root);need(listing.status==207&&listing.entries.size()==2,"owned depth-one list");
        auto find=[&](const DavReply& res,const std::string& name){for(const auto& x:res.entries)if(x.name==name)return x;throw std::runtime_error("missing expected fixture item "+name);};
        auto file=find(listing,"a b.txt");auto folder=find(listing,"folder");need(file.bytes&&*file.bytes==14&&!file.directory&&folder.directory,"entry properties");
        auto target=dir/"download.txt";auto result=client.download(file,target);need(result.status==200&&result.bytes==14,"download bytes");std::ifstream in(target,std::ios::binary);std::string value((std::istreambuf_iterator<char>(in)),{});need(value=="owned-content!","download content");in.close();
        reject([&]{client.download(file,target);},"overwrite local denied");
        auto own=dir/"upload.txt";{std::ofstream f(own,std::ios::binary);f<<"fixture-upload";}
        need(client.upload(root,own).status==201,"upload create");reject([&]{client.upload(root,own);},"overwrite remote denied");
        need(client.mkdir(root,"new folder").status==201,"mkdir");auto after=client.list(root);auto uploaded=find(after,"upload.txt");
        need(client.rename(uploaded,"renamed.txt").status==201,"rename");
        auto moved=find(client.list(root),"renamed.txt");need(client.remove(moved).status==204,"delete");
        auto empty=find(client.list(root),"new folder");need(client.remove(empty).status==204,"delete directory");
        need(client.list(root).entries.size()==2,"final listing");
        reject([&]{client.list("/other/");},"outside root list rejected");
        std::stop_source cancel;cancel.request_stop();reject([&]{client.list(root,cancel.get_token());},"pre-cancel");
        auto origin=Url::parse(argv[1]);
        reject([&]{parse_dav_multistatus("<!DOCTYPE x [<!ENTITY a SYSTEM 'file:///C:/private'>]><D:multistatus xmlns:D='DAV:'/>",origin,root);},"DTD refused");
        std::cout<<"PASS WebDAV actual list/download/upload/rename/mkdir/delete, TLS, no overwrite or outside root\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
