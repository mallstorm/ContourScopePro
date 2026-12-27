#pragma once
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
namespace contour {
class RawStream {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    RawStream(std::string host,unsigned short port,bool tls,std::stop_token stop);
    ~RawStream();
    RawStream(const RawStream&)=delete;RawStream& operator=(const RawStream&)=delete;
    void send(std::span<const std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout=std::chrono::seconds(5));
    // Zero means a bounded timeout, not EOF. EOF/errors throw.
    std::size_t receive(std::span<std::uint8_t> data,std::stop_token stop,std::chrono::milliseconds timeout);
};
}
