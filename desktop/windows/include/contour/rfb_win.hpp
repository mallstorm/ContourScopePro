#pragma once
#include "contour/rfb.hpp"
#include <memory>
#include <functional>
namespace contour {
enum class RfbPhase {off,connecting,ready,error};
struct RfbState {RfbPhase phase=RfbPhase::off;std::string note,name;std::shared_ptr<const RfbFrame> frame;bool control=false;unsigned width=0,height=0;};
class NativeRfb {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    NativeRfb();~NativeRfb();NativeRfb(const NativeRfb&)=delete;NativeRfb& operator=(const NativeRfb&)=delete;
    void start(std::string host,unsigned short port,std::string password,std::function<void()> changed);
    void stop();
    RfbState state()const;
    void control(bool enabled);
    void release_inputs();
    void pointer(unsigned x,unsigned y,unsigned mask);
    void key(std::uint32_t keysym,bool down);
};
}
