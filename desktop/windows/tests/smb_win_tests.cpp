#include "contour/smb_win.hpp"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
using namespace contour;
void require(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F> void reject(F f,const char* why){bool ok=false;try{f();}catch(const std::exception&){ok=true;}require(ok,why);}
int main(int argc,char** argv){
    try{
        if(argc!=4)throw std::runtime_error("fixture share, domain, user required");
        const auto* password=std::getenv("CONTOUR_SMB_FIXTURE_PASSWORD");const auto* target=std::getenv("CONTOUR_SMB_FIXTURE_TARGET");
        require(password&&*password&&target&&*target,"fixture test environment missing");
        auto endpoint=smb_endpoint("127.0.0.1","445",argv[1],argv[2],argv[3]);SmbClient client(endpoint,password);
        auto root=client.list("");require(root.dialect>=0x300&&root.path.empty(),"SMB3 root not verified");
        const SmbEntry* file=nullptr;bool folder=false,junction=false;
        for(const auto& item:root.entries){if(item.name=="hello.txt")file=&item;if(item.directory&&item.name=="folder")folder=true;if(item.name=="junction")junction=true;}
        require(file&&!file->directory&&file->size==19&&folder,"root files not observed");
        require(!junction&&root.omitted>=1,"reparse directory not omitted");
        auto nested=client.list("folder");require(nested.entries.size()==1&&nested.entries[0].name=="inside.txt","nested directory incorrectly listed");
        auto out=std::filesystem::path(target);
        require(client.download("",*file,out)==19,"download size incorrect");
        std::ifstream in(out,std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(in)),{});require(bytes=="Contour SMB fixture","download data corrupted");in.close();
        reject([&]{client.download("",*file,out);},"existing output overwritten");
        require(std::filesystem::file_size(out)==19,"existing output changed");
        auto fake=*file;fake.size=1;auto wrong=out;wrong+=".wrong";reject([&]{client.download("",fake,wrong);},"changed size accepted");require(!std::filesystem::exists(wrong),"wrong file published");
        reject([&]{client.list("junction");},"reparse directory traversed");
        reject([&]{SmbClient wrong_password(endpoint,"Incorrect-CI-credential!");wrong_password.list("");},"wrong password accepted");
        std::stop_source cancelled;cancelled.request_stop();reject([&]{client.list("",cancelled.get_token());},"cancelled listing accepted");
        std::cout<<"PASS native Windows SMB3 encrypted authentication, directory listing, nested path, reparse refusal, exact file bytes, no overwrite, incorrect credentials and cancellation\n";return 0;
    }catch(const std::exception& e){std::cerr<<"SMB fixture failed: "<<e.what()<<"\n";return 1;}
}
