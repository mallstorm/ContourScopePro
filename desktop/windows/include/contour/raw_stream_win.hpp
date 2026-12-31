#pragma once
#include "contour/lan_plan.hpp"
#include <chrono>
#include <functional>
#include <optional>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
namespace contour {
struct RawStreamReceipt {std::string source,peer;unsigned short port=0,source_port=0;unsigned interface_index=0;};
class RawStreamScopeLease {
    struct Impl;std::unique_ptr<Impl> impl_;
    explicit RawStreamScopeLease(std::unique_ptr<Impl>);
    friend class RawStream;
public:
    ~RawStreamScopeLease();
    RawStreamScopeLease(const RawStreamScopeLease&)=delete;RawStreamScopeLease& operator=(const RawStreamScopeLease&)=delete;
    // Owner callback must be thread-safe/nonblocking; no UI or network work.
    static std::shared_ptr<RawStreamScopeLease> for_lan(const LanScope&,std::string peer,unsigned short port,std::string scope_digest,std::string route_digest,std::function<bool()> owner);
    // Owned loopback tests only, never production UI.
    static std::shared_ptr<RawStreamScopeLease> loopback_fixture(unsigned short port,std::function<bool()> owner);
    void revoke()noexcept;bool revoked()const noexcept;
    std::optional<RawStreamReceipt> receipt()const;
    bool matches_endpoint(std::string_view peer,unsigned short port)const noexcept;
};
class RawStream {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    RawStream(std::string host,unsigned short port,bool tls,std::stop_token stop);
    // Scoped transport consumes an exact single-use lease. TLS uses ordinary
    // platform trust and numeric IP identity; no application fallback.
    RawStream(std::shared_ptr<RawStreamScopeLease>,bool tls,std::stop_token stop);
    ~RawStream();
    // Worker only: may passively observe the physical interface. UI must use
    // its live owner ticket and lease revoked() without synchronous sampling.
    // Check before consuming caller-owned returned bytes. Revocation cannot
    // retract data already returned to a caller or already sent on the wire.
    bool scoped_current()const noexcept;
    RawStream(const RawStream&)=delete;RawStream& operator=(const RawStream&)=delete;
    void send(std::span<const std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout=std::chrono::seconds(5));
    // Zero means a bounded timeout, not EOF. EOF/errors throw.
    std::size_t receive(std::span<std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout);
};
}
