#pragma once
#include "domain.hpp"
namespace contour {
struct GatewayProfile {
    std::string protocol,host,user,password,sni,flow;
    std::string transport="tcp",security="tls",fingerprint,server_key,short_id,spider_path,transport_host,transport_path,service,mode,obfs_password;
    std::vector<std::string> alpn;
    Json singbox; // validated fields for protocol-specific native backend
    Json wireguard; // validated device settings, without endpoint; no OS TUN
    unsigned short port=0;
    static GatewayProfile parse(std::string input);
    Json outbound() const;
    bool requires_singbox() const;
    bool singbox_tcp_only() const;
    Json singbox_outbound(const std::string& tag) const;
};
std::string wireguard_ini_uri(std::string input);
enum class GatewayIngress { socks5, http };
struct SingBoxEndpoint {GatewayProfile profile;unsigned short port{};std::string user,password;GatewayIngress ingress=GatewayIngress::socks5;};
Json singbox_config(const std::vector<SingBoxEndpoint>& endpoints);
// Stable authenticated loopback SOCKS5 with observed primary then explicit reserves.
Json gateway_pool_config(const std::vector<GatewayProfile>& profiles,unsigned short port,const std::string& local_user,const std::string& local_password);
Json gateway_config(const GatewayProfile& profile,unsigned short port,const std::string& local_user,const std::string& local_password,GatewayIngress ingress=GatewayIngress::socks5);
}
