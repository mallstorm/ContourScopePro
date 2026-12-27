#pragma once
#include "contour/media.hpp"
#include <windows.h>
#include <filesystem>
#include <memory>
namespace contour {
// All methods on the owning STA thread. Callback posts a generation + native event only.
class NativeMedia {
public:
    NativeMedia(HWND owner,UINT message,HWND video);
    ~NativeMedia();
    NativeMedia(const NativeMedia&)=delete;
    NativeMedia& operator=(const NativeMedia&)=delete;
    bool open(const std::filesystem::path& path);
    bool open_url(const std::string& url);
    bool play();bool pause();bool seek(double seconds);bool volume(double value);
    void close();void repaint();void poll();
    void native_event(std::uint64_t generation,DWORD event);
    const MediaState& state()const;
private:struct Impl;std::unique_ptr<Impl> impl_;
};
}
