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
#include <array>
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
enum class ScopedMqttTransport {unspecified,plain,tls};
enum class ScopedMqttAuth {unspecified,none,credentials};
struct ScopedMqttCredentials{std::string user,password;~ScopedMqttCredentials(){mqtt::clear(user);mqtt::clear(password);}};
inline bool scoped_mqtt_transport_allowed(ScopedMqttTransport mode,bool required_tls)noexcept{
    return mode==ScopedMqttTransport::tls||(!required_tls&&mode==ScopedMqttTransport::plain);
}
// Worker only. Exact immutable transport/lease/token; no automatic app
// operation/reconnect/DISCONNECT. Events returned are caller-owned, wipe after use.
class ScopedMqttClient{
    using Clock=std::chrono::steady_clock;
    const std::shared_ptr<RawStreamScopeLease> lease_;
    const std::stop_token token_;
    RawStream stream_;mqtt::Reader reader_{true};
    enum class Pending {none,subscribe,unsubscribe};
    Pending pending_=Pending::none;std::string pending_filter_;std::uint16_t pending_id_=0;
    Clock::time_point pending_since_{},last_sent_{},ping_sent_{};
    std::array<std::string,16> filters_{};
    std::uint32_t next_id_=0;std::uint64_t received_=0;bool ping_wait_=false,closed_=false;
    void token(std::stop_token)const;
    void current();
    void clear_owned()noexcept;
    void send(mqtt::Bytes);
    std::optional<mqtt::Packet> packet(std::chrono::milliseconds);
    std::uint16_t allocate_id();
public:
    ScopedMqttClient(std::string host,unsigned short port,ScopedMqttTransport mode,bool required_tls,std::string_view client,ScopedMqttAuth auth,std::function<ScopedMqttCredentials()> provider,std::shared_ptr<RawStreamScopeLease>,std::stop_token);
    ~ScopedMqttClient();
    bool scoped_current(std::stop_token)noexcept;
    std::uint16_t subscribe(std::string_view filter,std::stop_token);
    std::uint16_t unsubscribe(std::string_view filter,std::stop_token);
    void publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain,std::stop_token);
    std::optional<MqttEvent> poll(std::stop_token,std::chrono::milliseconds);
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
