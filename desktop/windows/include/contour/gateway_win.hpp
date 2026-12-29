#pragma once
#include "gateway.hpp"
#include <filesystem>
#include <memory>
#include <utility>
#include <optional>
#include <cstdint>
#include <atomic>
#include "rotation_score.hpp"
namespace contour {
struct SecureDnsEndpoint;
enum class GatewayPhase { off, starting, listening, error };
class GatewayProbeBinding {
    friend class NativeGateway;
    friend class NativeDpi;
    friend class NativeSmartDnsGateway;
    unsigned short port_=0;std::uint32_t pid_=0;std::string user_,password_;std::shared_ptr<void> process_;std::shared_ptr<std::atomic_bool> lease_;bool requires_auth_=true;
    GatewayProbeBinding(unsigned short,std::uint32_t,std::string,std::string,std::shared_ptr<void>,std::shared_ptr<std::atomic_bool> lease={},bool requires_authentication=true);
public:
    GatewayProbeBinding(GatewayProbeBinding&&)noexcept;GatewayProbeBinding& operator=(GatewayProbeBinding&&)noexcept;
    GatewayProbeBinding(const GatewayProbeBinding&)=delete;GatewayProbeBinding& operator=(const GatewayProbeBinding&)=delete;
    ~GatewayProbeBinding();
    unsigned short port()const noexcept{return port_;}
    const std::string& user()const noexcept{return user_;}
    const std::string& password()const noexcept{return password_;}
    bool requires_authentication()const noexcept{return requires_auth_;}
    bool valid()const noexcept;
};
bool native_classic_relay_supported(const GatewayProfile& p) noexcept;
class NativeGateway {
    struct Impl;std::unique_ptr<Impl> p_;
    void start_core(const std::filesystem::path&,const std::vector<GatewayProfile>&,GatewayIngress);
    void launch_core(const std::filesystem::path&,bool,std::string);
    void start_pool_common(const std::filesystem::path&,std::vector<GatewayProfile>,bool,unsigned,bool);
    void start_pool_bound(const std::filesystem::path&,const std::vector<GatewayProfile>&);
public:
    NativeGateway();~NativeGateway();
    NativeGateway(const NativeGateway&)=delete;NativeGateway& operator=(const NativeGateway&)=delete;
    void start(const std::filesystem::path& exe,const GatewayProfile& profile,GatewayIngress ingress=GatewayIngress::socks5);
    // Explicit native TCP SOCKS5-to-classic-proxy local relay, no Go core or system networking changes.
    void start_native_socks(const GatewayProfile& profile);
    bool native_socks_active()const noexcept;
    void start_singbox(const std::filesystem::path& xray,const std::vector<GatewayProfile>& profiles);
    void start_pool(const std::filesystem::path& xray,std::vector<GatewayProfile> profiles,unsigned rotation_seconds=0,bool score_mode=false);
    // Disposable hosted CI only; owned loopback profiles, fixed .invalid probe URL.
    void start_pool_fixture(const std::filesystem::path& xray,std::vector<GatewayProfile> profiles,unsigned rotation_seconds=0,bool score_mode=false);
    void start_dns_probe(const std::filesystem::path& xray,const SecureDnsEndpoint& endpoint,const std::string& domain);
    void start_dns_route(const std::filesystem::path& xray,const SecureDnsEndpoint& endpoint,const std::vector<std::string>& domains,bool fixture=false);
    std::shared_ptr<void> owned_dns_process()const;
    std::uint32_t terminate_owned_dns_fixture(); // duplicated observation handle; does not keep child alive
    GatewayProfile local_profile(std::size_t index) const;
    std::optional<std::size_t> rotation_slot()const noexcept;
    struct RatingSnapshot{std::optional<std::size_t> preferred;std::vector<ServerRating> ratings;std::uint64_t now_ms=0;};
    std::optional<RatingSnapshot> rating_snapshot()const;
    void stop() noexcept;
    GatewayPhase poll();
    unsigned short port() const;
    std::string user() const;
    std::string password() const;
    std::string error() const;
    std::optional<GatewayProbeBinding> probe_binding()const;
};
// Local ByeDPI SOCKS5 module. Does not install services, intercept system traffic,
 // claim public reachability, or start without an explicit request.
enum class DpiStrategy { split1, split2, split3, sni1, sni3, tls1, tls5, tls_split, win_disorder, split5, sni2, sni5, sni_mid, tls2, tls3, tls_mid, disorder1, disorder_sni, disorder_sni3, oob1, oob_sni, disoob1, disoob_sni, tls_split3, tls_disorder, fake4, fake6, fake8, fake10, fake_split6, fake_disorder8, fake_sni6 };
std::vector<std::pair<DpiStrategy,std::string>> dpi_strategies();
// Only position forms verified by the bundled Windows ByeDPI 0.17.3 presets.
struct DpiOptions {
    std::string split, tls_record, disorder, oob, disoob, fake, fake_ttl, fake_sni, protocol, http_mod, tls_minor, oob_byte;
    bool passthrough=false; // Explicit control profile, no DPI treatment.
    bool operator==(const DpiOptions&) const = default;
};
DpiOptions dpi_options(DpiStrategy strategy);
std::wstring dpi_arguments(const DpiOptions& options);
DpiOptions parse_dpi_arguments(const std::string& text);
Json dpi_options_json(const DpiOptions& options);
DpiOptions dpi_options_from_json(const Json& value);
class NativeDpi {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeDpi();~NativeDpi();
    NativeDpi(const NativeDpi&)=delete;NativeDpi& operator=(const NativeDpi&)=delete;
    void start(const std::filesystem::path& exe,DpiStrategy strategy=DpiStrategy::split1);
    void start(const std::filesystem::path& exe,const DpiOptions& options);
    void stop() noexcept;
    GatewayPhase poll();
    unsigned short port() const;
    std::string error() const;
    // Capability for the exact supervisor-owned unauthenticated loopback listener.
    std::optional<GatewayProbeBinding> probe_binding()const;
};
// Explicit per-client loopback SOCKS5 CONNECT with DNS from one selected DoH resolver.
 // Named public destinations only, authenticated, no OS proxy/DNS/route changes.
enum class SmartDnsGatewayPhase {off,starting,listening,stopping,error};
class NativeSmartDnsGateway {
    struct Impl;std::unique_ptr<Impl> p_;
    void start_impl(const Url&,bool);
public:
    NativeSmartDnsGateway();~NativeSmartDnsGateway();
    NativeSmartDnsGateway(const NativeSmartDnsGateway&)=delete;NativeSmartDnsGateway& operator=(const NativeSmartDnsGateway&)=delete;
    void start(const Url& endpoint);
    void start(const SecureDnsEndpoint& endpoint);
    void start_secure_fixture(const SecureDnsEndpoint& endpoint,unsigned short target_port);
    // Owned fixture restricted to loopback resolver and exact synthetic hostname/port.
    void start_fixture(const Url& endpoint);
    void request_stop() noexcept;
    void stop() noexcept;
    SmartDnsGatewayPhase poll();
    unsigned short port() const;
    std::string user() const;
    std::string password() const;
    std::string error() const;
    std::optional<GatewayProbeBinding> probe_binding()const;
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
class NativeI2p {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeI2p();~NativeI2p();
    NativeI2p(const NativeI2p&)=delete;NativeI2p& operator=(const NativeI2p&)=delete;
    void start(const std::filesystem::path& exe,const std::filesystem::path& data,bool enable_network=true);
    bool stop() noexcept;
    GatewayPhase poll();
    unsigned short port() const;
    std::string error() const;
};
std::filesystem::path bundled_i2p();
std::filesystem::path bundled_tor();
std::filesystem::path bundled_dpi();
std::filesystem::path bundled_xray();
}
