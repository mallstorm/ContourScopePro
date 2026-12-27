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
        reject([&]{client.list("junction/child");},"intermediate reparse directory traversed");
        reject([&]{SmbClient wrong_password(endpoint,"Incorrect-CI-credential!");wrong_password.list("");},"wrong password accepted");
        std::stop_source cancelled;cancelled.request_stop();reject([&]{client.list("",cancelled.get_token());},"cancelled listing accepted");
        auto new_file=out;new_file+=".input";std::string payload;payload.reserve(150003);for(unsigned i=0;i<150003;i++)payload+=static_cast<char>((i*29+17)%256);
        {std::ofstream local(new_file,std::ios::binary);local.write(payload.data(),static_cast<std::streamsize>(payload.size()));require(local.good(),"local fixture write");}
        auto entry_named=[&](std::string directory,std::string name){auto listing=client.list(directory);for(auto item:listing.entries)if(item.name==name)return item;throw std::runtime_error("Expected named SMB fixture object absent");};
        std::cout<<"SMB fixture: upload root" <<std::endl;
        require(client.upload("","uploaded.bin",new_file)==payload.size(),"upload byte count incorrect");
        auto uploaded=entry_named("","uploaded.bin");require(uploaded.size==payload.size()&&uploaded.inode!=0,"upload identity missing");
        auto downloaded=out;downloaded+=".roundtrip";require(client.download("",uploaded,downloaded)==payload.size(),"roundtrip count");
        {std::ifstream roundtrip(downloaded,std::ios::binary);require(std::string((std::istreambuf_iterator<char>(roundtrip)),{})==payload,"roundtrip bytes differ");}
        reject([&]{client.upload("","hello.txt",new_file);},"upload overwrote existing remote file");
        require(entry_named("","hello.txt").size==19,"existing remote file changed");
        std::cout<<"SMB fixture: upload nested" <<std::endl;
        require(client.upload("folder","inside-upload.bin",new_file)==payload.size(),"nested upload failed");
        std::cout<<"SMB fixture: mkdir root" <<std::endl;
        client.mkdir("","new-folder");reject([&]{client.mkdir("","new-folder");},"existing remote folder overwritten");
        auto created=entry_named("","new-folder");require(created.directory&&created.inode!=0,"new directory missing");
        std::cout<<"SMB fixture: upload empty directory" <<std::endl;
        require(client.upload("new-folder","to-remove.bin",new_file)==payload.size(),"upload to created folder failed");
        reject([&]{client.remove("",entry_named("","new-folder"));},"nonempty directory deleted");
        auto stale=entry_named("new-folder","to-remove.bin");auto fake_id=stale;fake_id.inode^=1;
        reject([&]{client.rename("new-folder",fake_id,"bad.bin");},"stale remote ID accepted");
        reject([&]{client.remove("new-folder",fake_id);},"stale remote ID deleted");
        std::cout<<"SMB fixture: rename nested" <<std::endl;
        client.rename("new-folder",stale,"renamed.bin");auto renamed=entry_named("new-folder","renamed.bin");
        require(renamed.inode==stale.inode&&renamed.size==stale.size,"rename did not preserve file identity");
        reject([&]{client.rename("",uploaded,"hello.txt");},"rename overwrote existing remote file");
        require(entry_named("","uploaded.bin").inode==uploaded.inode,"rename conflict changed source");
        std::cout<<"SMB fixture: remove nested" <<std::endl;
        client.remove("new-folder",renamed);auto empty=client.list("new-folder");require(empty.entries.empty(),"removed file still listed");
        std::cout<<"SMB fixture: remove empty directory" <<std::endl;
        client.remove("",entry_named("","new-folder"));reject([&]{client.list("new-folder");},"removed directory still openable");
        reject([&]{client.upload("junction","escape.bin",new_file);},"upload followed a junction");
        reject([&]{client.mkdir("junction","escape-folder");},"mkdir followed a junction");
        reject([&]{client.upload("","cancelled.bin",new_file,cancelled.get_token());},"pre-cancelled upload accepted");
        for(const auto& item:client.list("").entries)require(!item.name.starts_with("Contour-part-")&&item.name!="cancelled.bin","unexpected partial remote fixture file");
        std::cout<<"PASS native Windows SMB3 encrypted authentication, directory listing, nested path, reparse refusal, exact file bytes, no overwrite, incorrect credentials and cancellation; atomic upload, nested creation, identity-bound rename/delete, no overwrite or escape\n";return 0;
    }catch(const std::exception& e){std::cerr<<"SMB fixture failed: "<<e.what()<<"\n";return 1;}
}
