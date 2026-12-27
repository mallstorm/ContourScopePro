#pragma once
#include "contour/mqtt_wire.hpp"
#include "contour/raw_stream_win.hpp"
#include <chrono>
#include <deque>
#include <optional>
#include <map>
#include <functional>
#include <mutex>
#include <condition_variable>
#include <thread>
namespace contour {
struct MqttEvent {
    enum class Kind {message,subscribed,unsubscribed,ping};
    Kind kind;std::optional<mqtt::Message> message;std::uint16_t id=0;
};
class MqttClient {
    using Clock=std::chrono::steady_clock;
    RawStream stream_;mqtt::Reader reader_;
    std::uint16_t next_id_=0;
    std::map<std::uint16_t,Clock::time_point> subs_,unsubs_;
    Clock::time_point last_sent_,ping_sent_{};
    bool ping_wait_=false,closed_=false;
    std::optional<mqtt::Packet> packet(std::stop_token,std::chrono::milliseconds);
    void send(mqtt::Bytes,std::stop_token,bool sensitive=false);
    std::uint16_t id();
public:
    MqttClient(std::string host,unsigned short port,bool tls,std::string client,std::string user,std::string password,std::stop_token stop);
    ~MqttClient()=default;
    std::uint16_t subscribe(std::string_view filter,std::stop_token);
    std::uint16_t unsubscribe(std::string_view filter,std::stop_token);
    void publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain,std::stop_token);
    // QoS0 transmit is not a broker/destination acknowledgement.
    std::optional<MqttEvent> poll(std::stop_token,std::chrono::milliseconds timeout);
    void close(std::stop_token);
};
struct MqttState{
    enum class Phase {off,connecting,connected,failed};
    Phase phase=Phase::off;
    std::string note="Отключено";
    std::vector<std::string> lines;
    unsigned received=0;
};
class NativeMqtt{
    struct Action {enum class Kind{subscribe,unsubscribe,publish};Kind kind;std::string topic;std::string payload;bool retain=false;};
    mutable std::mutex mutex_;std::condition_variable closed_;
    std::jthread worker_;
    MqttState state_;
    std::deque<Action> actions_;
    bool closing_=false;
    std::function<void()> notify_;
    void report(std::string line);
    void phase(MqttState::Phase,std::string note);
    bool queue(Action);
public:
    NativeMqtt()=default;
    ~NativeMqtt();
    NativeMqtt(const NativeMqtt&)=delete;
    MqttState state()const;
    void start(std::string host,unsigned short port,bool tls,std::string client,std::string user,std::string pass,std::function<void()> notify);
    bool subscribe(std::string topic);
    bool unsubscribe(std::string topic);
    bool publish(std::string topic,std::string payload,bool retain);
    void stop();
};
}
