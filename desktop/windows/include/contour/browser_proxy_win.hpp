#pragma once
#include <memory>
#include <string>
namespace contour {
enum class BrowserMode { web, tor, i2p };
// Private browser-only loopback SOCKS bridge. It never resolves an address or
// creates any outbound socket except to the exact validated local SOCKS upstream.
class BrowserProxyBridge {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    BrowserProxyBridge();~BrowserProxyBridge();
    BrowserProxyBridge(const BrowserProxyBridge&)=delete;BrowserProxyBridge& operator=(const BrowserProxyBridge&)=delete;
    void start(BrowserMode mode,unsigned short upstream);
    void stop() noexcept;
    bool alive()const;
    unsigned short port()const;
    std::string probe_host()const;
    std::string probe_title()const;
    bool probe_observed()const;
    std::string probe_diagnostics()const;
};
bool browser_private_host_allowed(BrowserMode mode,const std::string& host);
}
