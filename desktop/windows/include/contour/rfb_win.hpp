#pragma once
#include "contour/rfb.hpp"
#include "contour/lan_plan.hpp"
#include <optional>
#include <memory>
#include <functional>
namespace contour {
enum class RfbPhase {off,connecting,ready,error};
struct RfbState {RfbPhase phase=RfbPhase::off;std::string note,name;std::shared_ptr<const RfbFrame> frame;bool control=false;unsigned width=0,height=0;};
// Classic VNC has no encryption or verified server identity. The scoped
// transport proves only the selected physical path and numeric peer.
enum class RfbAuthMode {none,classic_password};
struct RfbScopedReceipt {std::string source,peer;unsigned short port=0,source_port=0;unsigned interface_index=0;};
class RfbScopeLease {
    struct Impl;std::unique_ptr<Impl> impl_;
    explicit RfbScopeLease(std::unique_ptr<Impl>);
    friend class NativeRfb;
public:
    ~RfbScopeLease();RfbScopeLease(const RfbScopeLease&)=delete;RfbScopeLease& operator=(const RfbScopeLease&)=delete;
    // Owner callback must be thread-safe/nonblocking; no UI or network work.
    static std::shared_ptr<RfbScopeLease> for_lan(const LanScope&,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner);
    // Owned loopback tests only, never production UI.
    static std::shared_ptr<RfbScopeLease> loopback_fixture(unsigned short port,std::function<bool()> owner);
    void revoke()noexcept;bool revoked()const noexcept;
    std::optional<RfbScopedReceipt> receipt()const;
};
class NativeRfb {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    NativeRfb();~NativeRfb();NativeRfb(const NativeRfb&)=delete;NativeRfb& operator=(const NativeRfb&)=delete;
    void start(std::string host,unsigned short port,std::string password,std::function<void()> changed);
    // Scoped E1 is view-only. A new exact lease is consumed once. Password
    // provider is invoked at most once only after the actual bound socket,
    // selected classic challenge and fresh owner are verified. No fallback.
    // Provider must return promptly, without UI/network interaction. Revoke
    // blocks subsequent wire output even if an already-authorized provider
    // has not yet returned. Notification conveys no frame payload; use state().
    void start_scoped(std::shared_ptr<RfbScopeLease>,RfbAuthMode,std::function<std::string()> release_password,std::function<void()> changed);
    // Immediate logical revoke and exact socket shutdown, without join.
    // Owner must ultimately call stop()/destroy off the UI thread.
    void request_stop_scoped()noexcept;
    void stop();
    RfbState state()const;
    void control(bool enabled);
    void release_inputs();
    void pointer(unsigned x,unsigned y,unsigned mask);
    void key(std::uint32_t keysym,bool down);
};
}
