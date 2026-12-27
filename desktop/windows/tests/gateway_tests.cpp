#include "contour/gateway.hpp"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <stdexcept>
using namespace contour;
int main(int argc,char** argv){try{
    if(argc==4&&std::string(argv[1])=="--emit-wg"){
        std::ifstream in(std::filesystem::path(argv[2]),std::ios::binary);if(!in)throw std::runtime_error("Owned WG fixture missing");
        std::string content((std::istreambuf_iterator<char>(in)),{});auto p=GatewayProfile::parse(content);
        if(p.protocol!="wireguard")throw std::runtime_error("WG fixture profile required");
        std::ofstream out(std::filesystem::path(argv[3]),std::ios::binary);out<<gateway_config(p,12345,"contour","synthetic-password").dump();if(!out)throw std::runtime_error("WG fixture write failed");return 0;
    }
    if(argc==3&&std::string(argv[1])=="--emit-pool"){
        std::ofstream out(std::filesystem::path(argv[2]),std::ios::binary);
        out<<gateway_pool_config({GatewayProfile::parse("socks5://127.0.0.1:1080"),GatewayProfile::parse("socks5://127.0.0.1:1081")},12345,"contour","synthetic-pool-password").dump();if(!out)throw std::runtime_error("Pool fixture write failed");return 0;
    }
    auto need=[](bool value){if(!value)throw std::runtime_error("Gateway invariant");};
    auto direct=GatewayProfile::parse("direct");auto socks=GatewayProfile::parse("socks5://user:pass@127.0.0.1:1080");need(socks.port==1080&&socks.user=="user"&&socks.password=="pass");
    auto reserve=GatewayProfile::parse("socks5://127.0.0.1:1081");auto pool=gateway_pool_config({socks,reserve},12345,"contour","synthetic-pool-password");
    need(pool["inbounds"][0]["settings"]["auth"]=="password"&&pool["outbounds"][0]["protocol"]=="blackhole"&&pool["routing"]["balancers"][0]["fallbackTag"]=="pool-reserve-loop"&&pool["routing"]["balancers"][1]["fallbackTag"]=="deny"&&pool["observatory"]["probeURL"]=="https://www.gstatic.com/generate_204");
    auto scored=gateway_score_config({socks,reserve},{12345,12346},{12347,12348},"contour","synthetic-pool-password");
    need(scored["inbounds"].size()==4&&scored["routing"]["rules"].back()["outboundTag"]=="rotate-observed-1-end"&&scored["inbounds"].back()["port"]==12348);
    bool overlap=false;try{(void)gateway_score_config({socks,reserve},{12345,12346},{12345,12348},"contour","synthetic-pool-password");}catch(...){overlap=true;}need(overlap);
    auto rotating=gateway_rotation_config({socks,reserve},{12345,12346},"contour","synthetic-pool-password");
    need(rotating["inbounds"].size()==2&&rotating["inbounds"][1]["port"]==12346&&rotating["inbounds"][1]["settings"]["udp"]==false&&rotating["outbounds"][0]["protocol"]=="blackhole"&&rotating["routing"]["balancers"][0]["selector"][0]=="rotate-observed-0-end"&&rotating["routing"]["balancers"][2]["fallbackTag"]=="deny");
    need(gateway_rotation_slot(0,60,2)==0&&gateway_rotation_slot(59,60,2)==0&&gateway_rotation_slot(60,60,2)==1&&gateway_rotation_slot(120,60,2)==0&&gateway_rotation_slot(180,60,3)==0);
    for(auto invalid_ports:std::vector<std::vector<unsigned short>>{{12345},{12345,12345},{0,12346}}){bool rejected=false;try{(void)gateway_rotation_config({socks,reserve},invalid_ports,"contour","synthetic-pool-password");}catch(...){rejected=true;}need(rejected);}
    bool bad_interval=false;try{(void)gateway_rotation_slot(1,0,2);}catch(...){bad_interval=true;}need(bad_interval);
    for(auto invalid_pool:std::vector<std::vector<GatewayProfile>>{{socks},{socks,socks},{socks,direct},{direct,socks}}){bool rejected=false;try{(void)gateway_pool_config(invalid_pool,12345,"contour","synthetic-pool-password");}catch(...){rejected=true;}need(rejected);}
    auto vless=GatewayProfile::parse("vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&type=tcp&sni=example.com&encryption=none&flow=xtls-rprx-vision");
    need(vless.outbound()["streamSettings"]["security"]=="tls");
    auto cfg=gateway_config(socks,12345,"contour","abcdefghijklmnop");need(cfg["inbounds"][0]["listen"]=="127.0.0.1"&&cfg["inbounds"][0]["settings"]["auth"]=="password"&&cfg["inbounds"][0]["settings"]["udp"]==false);
    need(cfg["outbounds"][0]["protocol"]=="blackhole"&&cfg["outbounds"][1]["protocol"]=="socks"&&cfg["routing"]["rules"][0]["outboundTag"]=="selected");
    for(auto invalid:{"vless://garbage@example.com:443?security=tls","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=none","vless://12345678-1234-1234-1234-123456789abc@example.com:443?security=tls&allowInsecure=1","socks5://x@localhost:1","socks5://127.0.0.1:0","https://example.com:443?allowInsecure=1","trojan://@example.com:443","ss://none:pass@example.com:443","ss://aes-128-gcm:pass@example.com:443?plugin=unknown","socks5://localhost:1080?unused=1"}){bool rejected=false;try{(void)GatewayProfile::parse(invalid);}catch(...){rejected=true;}need(rejected);}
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
    const std::vector<std::pair<std::string,std::string>> extra{
       {"https-proxy","https://user:pass@example.com:443"},
       {"hy2-basic","hy2://fixture-secret@example.com:443/?sni=example.com&insecure=0"},
       {"hy2-salamander","hysteria2://fixture-secret@example.com:443?obfs=salamander&obfs-password=fixture-mask&sni=example.com"},
       {"trojan-tls","trojan://fixture-secret@example.com:443?security=tls"},
       {"ss-aead","ss://YWVzLTEyOC1nY206Zml4dHVyZS1zZWNyZXQ=@example.com:443"},
       {"vmess-tls","vmess://eyJ2IjoiMiIsInBzIjoiRml4dHVyZSIsImFkZCI6ImV4YW1wbGUuY29tIiwicG9ydCI6IjQ0MyIsImlkIjoiMTIzNDU2NzgtMTIzNC0xMjM0LTEyMzQtMTIzNDU2Nzg5YWJjIiwiYWlkIjoiMCIsInNjeSI6ImF1dG8iLCJuZXQiOiJ0Y3AiLCJ0eXBlIjoibm9uZSIsInRscyI6InRscyJ9"}};
    for(const auto& [name,uri]:extra){
        auto profile=GatewayProfile::parse(uri);auto config=gateway_config(profile,12345,"contour","synthetic-password");
        const auto out=config["outbounds"][1];
        if(name=="https-proxy")need(out["protocol"]=="http"&&out["streamSettings"]["security"]=="tls"&&out["streamSettings"]["tlsSettings"]["alpn"][0]=="http/1.1");
        if(name=="hy2-basic"||name=="hy2-salamander")need(out["protocol"]=="hysteria"&&out["settings"]["version"]==2&&out["streamSettings"]["hysteriaSettings"]["auth"]=="fixture-secret");
        if(name=="hy2-salamander")need(out["streamSettings"]["finalmask"]["udp"][0]["settings"]["password"]=="fixture-mask");
        if(name=="trojan-tls")need(out["protocol"]=="trojan"&&out["settings"]["password"]=="fixture-secret");
        if(name=="ss-aead")need(out["protocol"]=="shadowsocks"&&out["settings"]["method"]=="aes-128-gcm"&&out["settings"]["password"]=="fixture-secret");
        if(name=="vmess-tls")need(out["protocol"]=="vmess"&&out["settings"]["security"]=="auto");
        if(argc==3&&std::string(argv[1])=="--emit"){std::ofstream file(std::filesystem::path(argv[2])/(name+".json"),std::ios::binary);file<<config.dump();if(!file)throw std::runtime_error("Fixture write failed");}
    }
    need(GatewayProfile::parse("ss://YWVzLTEyOC1nY206Zml4dHVyZS1zZWNyZXRAZXhhbXBsZS5jb206NDQz").outbound()==GatewayProfile::parse("ss://aes-128-gcm:fixture-secret@example.com:443").outbound());
    need(GatewayProfile::parse("socks5h://example.com:1080").protocol=="socks5");
    need(GatewayProfile::parse("hy2://name%3Apassword@example.com?insecure=0").password=="name:password");
    for(const auto* bad:{"hy2://secret@example.com:443?insecure=1","hy2://secret@example.com:443?pinSHA256=1234","hy2://secret@example.com:443?obfs=salamander","hy2://secret@example.com:443?obfs=unknown","hy2://example.com:443"}){bool rejected=false;try{(void)GatewayProfile::parse(bad);}catch(...){rejected=true;}need(rejected);}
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
    const std::string wg_ini="[Interface]\nPrivateKey = mP+o4jHWOAtKB6sXJe8NY0EUCVSBrhFWkVgm8fKCtlA=\nAddress = 10.66.0.2/32, fd00::2/128\nDNS = 1.1.1.1, 2606:4700::1111\nMTU = 1400\nReserved = 1,2,3\n[Peer]\nPublicKey = EMHSWpFPwmvg6Th869cJZKKVH5Wy9Nb3FWXECBQDZBA=\nPresharedKey = FAkJIR3pZjXpKWXmA102XiGrGqwl7Dwko5pCmHsLBX8=\nAllowedIPs = 0.0.0.0/0, ::/0\nEndpoint = example.com:51820\nPersistentKeepalive = 25\n";
    auto wg=GatewayProfile::parse(wg_ini);auto wg_out=wg.outbound();
    need(wg.protocol=="wireguard"&&wg.port==51820&&wg_out["settings"]["noKernelTun"]==true&&wg_out["settings"]["address"][0]=="10.66.0.2"&&wg_out["settings"]["mtu"]==1400);
    need(wg_out["settings"]["peers"][0]["endpoint"]=="example.com:51820"&&wg_out["settings"]["peers"][0]["keepAlive"]==25&&wg_out["settings"]["reserved"][2]==3);
    need(GatewayProfile::parse(wireguard_ini_uri(wg_ini)).outbound()==wg_out);
    need(GatewayProfile::parse("wg://mP%2Bo4jHWOAtKB6sXJe8NY0EUCVSBrhFWkVgm8fKCtlA%3D@example.com:51820?address=10.66.0.2%2F32&publickey=EMHSWpFPwmvg6Th869cJZKKVH5Wy9Nb3FWXECBQDZBA%3D&allowedips=0.0.0.0%2F0").protocol=="wireguard");
    auto bad_wg=wg_ini;bad_wg.insert(bad_wg.find("[Peer]"),"PostUp = arbitrary\n");for(const auto& bad:std::vector<std::string>{bad_wg,wg_ini+"\n[Peer]\nPublicKey=x\n","wg://bad@example.com:51820?address=10.0.0.1&publickey=bad"}){
        bool rejected=false;try{(void)GatewayProfile::parse(bad);}catch(...){rejected=true;}need(rejected);
    }
    if(argc==3&&std::string(argv[1])=="--emit"){std::ofstream file(std::filesystem::path(argv[2])/"wireguard-ini.json",std::ios::binary);file<<gateway_config(wg,12345,"contour","synthetic-password").dump();if(!file)throw std::runtime_error("Fixture write failed");}
    std::cout<<"Gateway config and rejection tests passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what();return 1;}}
