#pragma once
#include "contour/rdp_endpoint.hpp"
#include <windows.h>
#include <memory>
#include <stdexcept>
namespace contour {
enum class RdpPhase{off,ready,connecting,connected,failed};
struct RdpState{RdpPhase phase=RdpPhase::off;std::string note="Отключено";};
struct RdpUnavailable:std::runtime_error{using std::runtime_error::runtime_error;};
class NativeRdp{
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    explicit NativeRdp(HWND parent);
    ~NativeRdp();
    NativeRdp(const NativeRdp&)=delete;NativeRdp& operator=(const NativeRdp&)=delete;
    // All operations on the STA UI thread; prepare does not contact the remote server.
    void prepare(const RdpEndpoint&);
    void connect();
    RdpState poll();
    void resize();
    void stop()noexcept;
};
}
