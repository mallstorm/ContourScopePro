#pragma once
#include "contour/rtsp_wire.hpp"
#include "contour/rtp_h264.hpp"
#include <memory>
#include <stop_token>
#include <chrono>
namespace contour {
class RtspSession {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    RtspSession(const rtsp::Uri&,std::string user,std::string password,std::stop_token);
    ~RtspSession();
    RtspSession(const RtspSession&)=delete;RtspSession& operator=(const RtspSession&)=delete;
    // Returns a complete Annex-B H.264 access unit; timeout is not an EOF.
    std::optional<rtp::AccessUnit> receive(std::stop_token,std::chrono::milliseconds timeout);
    unsigned lost()const;
    void close()noexcept;
};
}
