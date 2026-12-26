#include "contour/gateway.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){try{
    auto need=[](bool value){if(!value)throw std::runtime_error("Gateway invariant");};
    auto direct=GatewayProfile::parse("direct");auto socks=GatewayProfile::parse("socks5://user:pass@127.0.0.1:1080");need(socks.port==1080&&socks.user=="user"&&socks.password=="pass");
    auto vless=GatewayProfile::parse("vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&type=tcp&sni=example.com&encryption=none&flow=xtls-rprx-vision");
    need(vless.outbound()["streamSettings"]["security"]=="tls");
    auto cfg=gateway_config(socks,12345,"contour","abcdefghijklmnop");need(cfg["inbounds"][0]["listen"]=="127.0.0.1"&&cfg["inbounds"][0]["settings"]["auth"]=="password"&&cfg["inbounds"][0]["settings"]["udp"]==false);
    need(cfg["outbounds"][0]["protocol"]=="blackhole"&&cfg["outbounds"][1]["protocol"]=="socks"&&cfg["routing"]["rules"][0]["outboundTag"]=="selected");
    for(auto invalid:{"vless://garbage@example.com:443?security=tls","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=none","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&allowInsecure=1","socks5://x@localhost:1","socks5://127.0.0.1:0","https://example.com:443","socks5://localhost:1080?unused=1"}){bool rejected=false;try{(void)GatewayProfile::parse(invalid);}catch(...){rejected=true;}need(rejected);}
    std::cout<<"Gateway config and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
