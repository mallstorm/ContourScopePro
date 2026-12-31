#pragma once
#include <cstdint>
#include <span>
#include <string_view>
#include <string>
#include <array>
#include <vector>
namespace contour::telnet {
using Bytes=std::vector<std::uint8_t>;
struct Decoded {Bytes text,replies;};
class Decoder{
    enum class State{data,iac,option,sub,sub_iac};
    State state_=State::data;
    std::uint8_t verb_=0;
    std::size_t sub_count_=0;
    bool cr_=false;
    void data(Decoded&,std::uint8_t);
public:
    Decoded feed(std::span<const std::uint8_t>,bool sensitive=false);
    void clear() noexcept;
};
class TerminalText {
    enum class Escape {none,esc,csi,osc,osc_esc};
    Escape escape_=Escape::none;
    std::size_t escape_count_=0;
    std::array<std::uint8_t,4> utf_{};
    std::size_t utf_len_=0,utf_want_=0;
    bool raw_cr_=false;
    void byte(std::string&,std::uint8_t);
public:
    std::string feed(std::span<const std::uint8_t>,bool sensitive=false);
    void clear() noexcept;
    std::string finish();
};
Bytes line(std::string_view);
}
