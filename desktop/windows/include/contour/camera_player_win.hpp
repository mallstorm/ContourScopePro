#pragma once
#include "contour/rtsp_wire.hpp"
#include "contour/video_pixels.hpp"
#include <memory>
#include <functional>
#include <mutex>
#include <thread>
namespace contour {
enum class CameraPlayPhase{off,connecting,receiving,playing,failed};
struct CameraPlayState{
    CameraPlayPhase phase=CameraPlayPhase::off;
    std::string note="Отключено";
    std::shared_ptr<const CameraFrame> frame;
    unsigned decoded=0,lost=0;
    bool unavailable=false;
};
class NativeCameraPlayer{
    mutable std::mutex mutex_;std::jthread worker_;CameraPlayState state_;std::function<void()> notify_;
    void phase(CameraPlayPhase,std::string,bool unavailable=false);
    void publish(CameraFrame,unsigned decoded,unsigned lost);
public:
    ~NativeCameraPlayer();
    CameraPlayState state()const;
    void start(rtsp::Uri,std::string user,std::string password,std::function<void()> notify);
    void stop();
};
}
