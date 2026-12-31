#pragma once
#include "contour/rtsp_wire.hpp"
#include "contour/rtp_h264.hpp"
#include <memory>
#include <stop_token>
#include <chrono>
#include <functional>
#include <utility>
namespace contour {
class RawStreamScopeLease;
enum class RtspScopedAuth {none,digest};
using RtspCredentials=std::pair<std::string,std::string>;
class RtspSession {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    RtspSession(const rtsp::Uri&,std::string user,std::string password,std::stop_token);
    // Explicit optional memory-only G.711 mode; never selected by the legacy constructor.
    // All methods are owner-worker-only; cancellation comes from the exact constructor token.
    RtspSession(const rtsp::Uri&,std::string user,std::string password,std::stop_token,rtp::G711Law);
    // Selected local, explicit H.264 video only. None or Digest, never Basic.
    // Credentials released once after valid challenge and exact bound socket.
    // Provider must be thread-safe/nonblocking without UI/network interaction.
    RtspSession(const rtsp::Uri&,std::shared_ptr<RawStreamScopeLease>,RtspScopedAuth,
                std::function<RtspCredentials()>,std::stop_token);
    ~RtspSession();
    RtspSession(const RtspSession&)=delete;RtspSession& operator=(const RtspSession&)=delete;
    // Returns a complete Annex-B H.264 access unit; timeout is not an EOF.
    std::optional<rtp::AccessUnit> receive(std::stop_token,std::chrono::milliseconds timeout);
    // Nonblocking; receive() pumps the shared socket. No audio device/output or callback.
    // A stopped token immediately invalidates access. Pending PCM is wiped when the
    // owner observes cancellation or closes, not by an asynchronous callback.
    // Returned blocks remain caller-owned and must honor the same stop token.
    std::optional<rtp::G711Block> take_audio(std::stop_token);
    // Owning worker only; re-observe actual scope before/after native decode.
    bool scoped_current(std::stop_token)noexcept;
    unsigned lost()const;
    void close()noexcept;
};
}
