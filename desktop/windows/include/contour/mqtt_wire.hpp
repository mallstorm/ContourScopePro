#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
namespace contour::mqtt {
using Bytes=std::vector<std::uint8_t>;
constexpr std::size_t max_body=256*1024;
struct Packet {std::uint8_t header=0; Bytes body;};
struct Message {std::string topic; Bytes payload; bool retained=false;};
bool valid_utf8(std::string_view text);
bool valid_topic(std::string_view text,bool filter);
Bytes connect(std::string_view client,std::string_view user,std::string_view password);
Bytes subscribe(std::uint16_t id,std::string_view filter);
Bytes unsubscribe(std::uint16_t id,std::string_view filter);
Bytes publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain);
Bytes ping();
Bytes disconnect();
class Reader {
    Bytes pending_;
public:
    void feed(std::span<const std::uint8_t> bytes);
    std::optional<Packet> next();
};
void connack(const Packet& packet);
std::uint16_t suback(const Packet& packet);
std::uint16_t unsuback(const Packet& packet);
Message message(const Packet& packet);
bool pingresp(const Packet& packet);
}
