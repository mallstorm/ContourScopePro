#include "contour/gateway.hpp"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    auto need=[](bool value){if(!value)throw std::runtime_error("Gateway invariant");};
    auto direct=GatewayProfile::parse("direct");auto socks=GatewayProfile::parse("socks5://user:pass@127.0.0.1:1080");need(socks.port==1080&&socks.user=="user"&&socks.password=="pass");
    auto vless=GatewayProfile::parse("vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&type=tcp&sni=example.com&encryption=none&flow=xtls-rprx-vision");
    need(vless.outbound()["streamSettings"]["security"]=="tls");
    auto cfg=gateway_config(socks,12345,"contour","abcdefghijklmnop");need(cfg["inbounds"][0]["listen"]=="127.0.0.1"&&cfg["inbounds"][0]["settings"]["auth"]=="password"&&cfg["inbounds"][0]["settings"]["udp"]==false);
    need(cfg["outbounds"][0]["protocol"]=="blackhole"&&cfg["outbounds"][1]["protocol"]=="socks"&&cfg["routing"]["rules"][0]["outboundTag"]=="selected");
    for(auto invalid:{"vless://garbage@example.com:443?security=tls","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=none","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&allowInsecure=1","socks5://x@localhost:1","socks5://127.0.0.1:0","https://example.com:443","socks5://localhost:1080?unused=1"}){bool rejected=false;try{(void)GatewayProfile::parse(invalid);}catch(...){rejected=true;}need(rejected);}
    const std::string base="vless://12345678-1234-1234-1234-123456789abc@example.com:443?";
    const std::string reality="security=reality&sni=example.com&fp=chrome&pbk=9qnmoHhL3Y11QYT87kh2gG-wffp4nQBMjoY5sObegGw&sid=0123456789abcdef&spx=%2F";
    const std::vector<std::pair<std::string,std::string>> fixtures{
        {"tls-tcp","security=tls&type=tcp&flow=xtls-rprx-vision"},
        {"tls-ws","security=tls&type=ws&path=%2Fdemo%3Fed%3D1024&host=example.com&fp=chrome#Тест"},
        {"tls-grpc","security=tls&type=grpc&serviceName=fixture&mode=multi&alpn=h2"},
        {"tls-httpupgrade","security=tls&type=httpupgrade&path=%2Fsample&host=example.com"},
        {"tls-xhttp","security=tls&type=xhttp&path=%2Ffixture&mode=stream-up"},
        {"reality-tcp",reality+"&type=tcp&flow=xtls-rprx-vision"},
        {"reality-grpc",reality+"&type=grpc&serviceName=fixture"},
        {"reality-xhttp",reality+"&type=xhttp&path=%2Ffixture&mode=auto"}};
    for(const auto& [name,query]:fixtures){
        auto profile=GatewayProfile::parse(base+query);auto config=gateway_config(profile,12345,"contour","synthetic-password");
        auto stream=config["outbounds"][1]["streamSettings"];need(stream["security"]==profile.security);
        if(name=="tls-ws")need(stream["wsSettings"]["path"]=="/demo?ed=1024");
        if(name=="tls-grpc")need(stream["grpcSettings"]["multiMode"]==true&&stream["tlsSettings"]["alpn"][0]=="h2");
        if(name=="reality-tcp")need(stream["realitySettings"]["password"]=="9qnmoHhL3Y11QYT87kh2gG-wffp4nQBMjoY5sObegGw");
        if(argc==3&&std::string(argv[1])=="--emit"){
            auto path=std::filesystem::path(argv[2]);std::filesystem::create_directories(path);std::ofstream out(path/(name+".json"),std::ios::binary);out<<config.dump();if(!out)throw std::runtime_error("Fixture write failed");
        }
    }
    for(const auto& invalid:std::vector<std::string>{
        "security=tls&type=ws&flow=xtls-rprx-vision",
        "security=tls&type=ws&path=bad",
        "security=tls&type=grpc&alpn=http/1.1",
        "security=tls&type=xhttp&mode=invalid",
        reality+"&type=ws",
        "security=reality&type=tcp&fp=chrome&pbk=bad",
        "security=tls&type=tcp&headerType=http",
        "security=tls&type=tcp&security=reality",
        "security=tls&type=tcp&allowInsecure=1"
    }){bool rejected=false;try{(void)GatewayProfile::parse(base+invalid);}catch(...){rejected=true;}need(rejected);}
    std::cout<<"Gateway config and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
