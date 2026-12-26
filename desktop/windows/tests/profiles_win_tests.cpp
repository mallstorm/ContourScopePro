#include "contour/profiles_win.hpp"
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace contour;
namespace {
void require(bool yes,const char* error){if(!yes)throw std::runtime_error(error);}
struct Temp {std::filesystem::path path=std::filesystem::temp_directory_path()/(L"contour-profiles-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
~Temp(){std::error_code ec;std::filesystem::remove_all(path,ec);}};
}
int main(){try{Temp dir;
constexpr auto secret="socks5://user:private-test-secret@127.0.0.1:1080";
{Store store(dir.path);
require(saved_profiles(store).empty(),"Initial list not empty");
require(save_profile(store,secret),"Save failed");
require(!save_profile(store,std::string(secret)+"#duplicate"),"Duplicate accepted");
require(save_profile(store,"http://127.0.0.1:3128"),"Second profile failed");
const auto batch=parse_subscription(std::string(secret)+"\nhttp://127.0.0.1:3129\ninvalid\nhttp://127.0.0.1:3129#repeat");auto receipt=import_profiles(store,batch);require(receipt.added==1&&receipt.duplicates==2&&receipt.invalid==1,"Atomic batch counts");
require(import_profiles(store,batch).added==0,"Repeated import duplicated profiles");
auto blob=store.get("gateway-profiles-dpapi-v1");require(!blob.empty()&&blob.find("private-test-secret")==std::string::npos&&blob.find("socks5://")==std::string::npos,"Plaintext stored");
}
{Store store(dir.path);auto profiles=saved_profiles(store);require(profiles.size()==3&&profiles[0].port==1080,"Reopen lost profiles");require(load_profile(store,0).password=="private-test-secret","DPAPI roundtrip");remove_profile(store,1);require(saved_profiles(store).size()==2,"Delete failed");auto b=store.get("gateway-profiles-dpapi-v1");b[b.size()/2]=b[b.size()/2]=='a'?'b':'a';store.set("gateway-profiles-dpapi-v1",b);bool failed=false;try{save_profile(store,"http://127.0.0.1:4444");}catch(...){failed=true;}require(failed&&store.get("gateway-profiles-dpapi-v1")==b,"Damaged vault overwritten");}
std::cout<<"PASS real DPAPI profile persistence / duplicates / corruption / deletion\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL protected profile test: "<<e.what()<<"\n";return 1;}}
