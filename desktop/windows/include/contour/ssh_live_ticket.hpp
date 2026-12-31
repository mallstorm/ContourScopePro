#pragma once
#include <atomic>
#include <cstdint>
namespace contour {
// One immutable declaration deadline. Only successful authentication can
// transition the single consumed start to an active session. Revocation is sticky.
class SshLiveTicket {
    enum Phase : unsigned {draft,connecting,active,revoked};
    std::atomic_uint phase_{draft};
    const std::uint64_t expires_;
public:
    explicit SshLiveTicket(std::uint64_t expires) noexcept:expires_(expires){}
    bool valid(std::uint64_t now) const noexcept {
        const auto p=phase_.load();
        return p==active||((p==draft||p==connecting)&&expires_>1&&now<=expires_);
    }
    bool can_probe(std::uint64_t now)const noexcept{return phase_.load()==draft&&valid(now);}
    bool begin_auth(std::uint64_t now)noexcept{
        unsigned p=draft;return expires_>1&&now<=expires_&&phase_.compare_exchange_strong(p,connecting);
    }
    bool finish_auth(std::uint64_t now)noexcept{
        unsigned p=connecting;return expires_>1&&now<=expires_&&phase_.compare_exchange_strong(p,active);
    }
    bool authenticated()const noexcept{return phase_.load()==active;}
    void revoke()noexcept{phase_.store(revoked);}
};
}
