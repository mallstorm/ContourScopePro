#pragma once
#include <windows.h>
#include <filesystem>
#include <memory>
#include <cstdint>
#include <string>
#include <optional>
#include "contour/browser_proxy_win.hpp"
namespace contour {
enum class BrowserPhase { off, starting, verifying, ready, loading, error, unavailable };
struct BrowserSnapshot{BrowserPhase phase=BrowserPhase::off;BrowserMode mode=BrowserMode::web;std::string address,title,detail;int http_code=0;bool can_back=false,can_forward=false;std::uint64_t completed_navigation=0;};
// Existing installed runtime version query only; does not create a WebView environment.
std::optional<std::string> browser_runtime_version();
class NativeBrowser {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeBrowser(HWND notify,UINT message,HWND surface);~NativeBrowser();
    NativeBrowser(const NativeBrowser&)=delete;NativeBrowser& operator=(const NativeBrowser&)=delete;
    void start(const std::filesystem::path& data,BrowserMode mode,unsigned short upstream=0);
    void navigate(std::string url);
    void back();void forward();void reload();void stop_loading();void close()noexcept;
    void resize(int width,int height);
    BrowserSnapshot snapshot();
};
}
