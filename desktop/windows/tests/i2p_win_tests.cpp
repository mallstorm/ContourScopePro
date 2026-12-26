#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "contour/gateway_win.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
using namespace contour;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){
    auto root=std::filesystem::temp_directory_path()/(L"Contour-I2P-CI-"+std::to_wstring(GetCurrentProcessId()));
    bool own=false;
    try{
        require(argc==2&&!std::filesystem::exists(root),"I2P module and fresh test directory");
        std::filesystem::create_directory(root);own=true;
        NativeI2p i2p;auto exe=std::filesystem::absolute(argv[1]);auto data=root/L"Router";
        i2p.start(exe,data,false);
        for(int n=0;n<350&&i2p.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(i2p.poll()==GatewayPhase::listening,i2p.error().c_str());auto port=i2p.port();require(port!=0,"I2P local port");
        require(i2p.stop(),i2p.error().c_str());require(i2p.poll()==GatewayPhase::off&&i2p.port()==0,"I2P shutdown status");
        WSADATA w{};require(WSAStartup(MAKEWORD(2,2),&w)==0,"Winsock");
        SOCKET sock=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(port);
        int result=connect(sock,reinterpret_cast<const sockaddr*>(&addr),sizeof(addr));closesocket(sock);WSACleanup();require(result!=0,"I2P listener remains");
        i2p.start(exe,data,false);
        for(int n=0;n<350&&i2p.poll()==GatewayPhase::starting;++n)std::this_thread::sleep_for(std::chrono::milliseconds(100));
        require(i2p.poll()==GatewayPhase::listening,i2p.error().c_str());require(i2p.stop(),"Second graceful stop");
        auto copied=root/L"Module";std::filesystem::copy(exe.parent_path(),copied,std::filesystem::copy_options::recursive);
        bool changed=false;for(const auto& entry:std::filesystem::recursive_directory_iterator(copied/L"certificates"))if(entry.is_regular_file()){std::ofstream file(entry.path(),std::ios::binary|std::ios::app);file.put('x');file.close();changed=true;break;}
        require(changed,"Expected I2P certificate fixture");
        i2p.start(copied/L"i2pd.exe",root/L"Reject",false);
        require(i2p.poll()==GatewayPhase::error&&!std::filesystem::exists(root/L"Reject"),"Tampered certificates accepted");
        std::filesystem::remove_all(root);
        std::cout<<"PASS native headless I2P owned offline SOCKS5, private directory, graceful event stop, reopen and certificate tamper rejection\n";return 0;
    }catch(const std::exception& e){std::error_code ec;if(own)std::filesystem::remove_all(root,ec);std::cerr<<"FAIL I2P: "<<e.what()<<"\n";return 1;}
}
