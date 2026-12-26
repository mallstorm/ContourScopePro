#pragma once
#include "gateway.hpp"
#include <filesystem>
#include <memory>
namespace contour {
enum class GatewayPhase { off, starting, listening, error };
class NativeGateway {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeGateway();~NativeGateway();
    NativeGateway(const NativeGateway&)=delete;NativeGateway& operator=(const NativeGateway&)=delete;
    void start(const std::filesystem::path& exe,const GatewayProfile& profile,GatewayIngress ingress=GatewayIngress::socks5);
    void stop() noexcept;
    GatewayPhase poll();
    unsigned short port() const;
    std::string user() const;
    std::string password() const;
    std::string error() const;
};
std::filesystem::path bundled_xray();
}
