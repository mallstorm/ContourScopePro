#pragma once
#include "contour/raw_stream_win.hpp"
#include "contour/telnet_wire.hpp"
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
namespace contour {
enum class ConsoleKind {telnet,raw};
class ConsoleClient {
    RawStream stream_;ConsoleKind kind_;telnet::Decoder decoder_;telnet::TerminalText display_;
    std::uint64_t received_=0;
    std::shared_ptr<RawStreamScopeLease> scope_;
    std::stop_token scoped_stop_;
    void require_current(std::stop_token);
    void clear_scoped() noexcept;
public:
    ConsoleClient(std::string host,unsigned short port,bool tls,ConsoleKind,std::stop_token);
    // Worker-only exact one-use Telnet; no raw mode or implicit TLS fallback.
    ConsoleClient(std::string host,unsigned short port,bool tls,std::shared_ptr<RawStreamScopeLease>,std::stop_token);
    ~ConsoleClient();
    bool scoped_current() noexcept;
    std::string receive(std::stop_token,std::chrono::milliseconds timeout);
    void send_line(std::string_view line,std::stop_token);
};
struct ConsoleState{
    enum class Phase{off,connecting,connected,failed};
    Phase phase=Phase::off;std::string note="Отключено";std::string text;
};
class NativeConsole{
    mutable std::mutex mutex_;std::jthread worker_;ConsoleState state_;
    std::deque<std::string> queue_;std::function<void()> notify_;
    void phase(ConsoleState::Phase,std::string);
    void append(std::string);
public:
    ~NativeConsole();
    ConsoleState state()const;
    void start(std::string host,unsigned short port,bool tls,ConsoleKind kind,std::function<void()> notify);
    bool send(std::string line);
    void stop();
};
struct ScopedConsoleState {
    ConsoleState::Phase phase=ConsoleState::Phase::off;
    std::string note="Отключено",text;
    std::uint64_t generation=0;
    bool line_pending=false,cleanup_pending=false;
};
inline bool scoped_console_line_allowed(bool exact_generation,bool revoked,bool lease_revoked,bool connected,bool occupied)noexcept{
    return exact_generation&&!revoked&&!lease_revoked&&connected&&!occupied;
}
// Owner-thread methods only; native worker never captures App/HWND. State
// snapshots are caller-owned (wipe after use); no passive network calls on UI.
class ScopedNativeConsole {
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::jthread worker_;
    std::uint64_t next_generation_=0;
public:
    ~ScopedNativeConsole();
    ScopedConsoleState state()const;
    std::uint64_t start(std::string host,unsigned short port,bool tls,std::shared_ptr<RawStreamScopeLease>);
    bool send(std::uint64_t generation,std::string line);
    void request_stop(std::uint64_t generation); // no wait/join; stale generations ignored
    bool poll_cleanup(); // only native-signalled join
    void stop(); // explicit final/off-UI cleanup
};

}
