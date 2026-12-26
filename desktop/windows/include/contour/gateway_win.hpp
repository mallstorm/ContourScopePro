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
// Local ByeDPI SOCKS5 module. Does not install services, intercept system traffic,
 // claim public reachability, or start without an explicit request.
class NativeDpi {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeDpi();~NativeDpi();
    NativeDpi(const NativeDpi&)=delete;NativeDpi& operator=(const NativeDpi&)=delete;
    void start(const std::filesystem::path& exe);
    void stop() noexcept;
    GatewayPhase poll();
    unsigned short port() const;
    std::string error() const;
};
enum class TorPhase { off, starting, bootstrapping, ready, offline_test, error };
class NativeTor {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeTor();~NativeTor();
    NativeTor(const NativeTor&)=delete;NativeTor& operator=(const NativeTor&)=delete;
    void start(const std::filesystem::path& exe,const std::filesystem::path& data,bool enable_network=true);
    void stop() noexcept;
    TorPhase poll();
    int bootstrap_percent() const;
    unsigned short port() const; // exposed only after real bootstrap and owned SOCKS listener
    std::string error() const;
};
std::filesystem::path bundled_tor();
std::filesystem::path bundled_dpi();
std::filesystem::path bundled_xray();
}
