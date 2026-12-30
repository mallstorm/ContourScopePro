#pragma once
#include "contour/rtp_g711.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <stop_token>
namespace contour {
// C1 only: an owner-worker, memory-only PCM transfer contract. A sink must
// be nonblocking and must not retain the borrowed span. No device or clock
// scheduling is implemented here. Accepted copies cannot be recalled.
class PcmMemorySink {
public:
    virtual ~PcmMemorySink()=default;
    virtual std::size_t capacity()=0; // available samples, 0..1600
    virtual std::size_t write(std::span<const std::int16_t>)=0; // actual accepted prefix
    virtual bool reset()=0; // discard buffered samples, acknowledge new anchor
};
class PcmPlayout {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr std::size_t max_pending=rtp::g711_max_samples;
    struct Anchor {std::uint32_t rtp_timestamp;Clock::time_point observed;};
    enum class State{ready,stopped,failed};
private:
    const std::stop_token token_;
    const std::uint64_t generation_;
    PcmMemorySink& sink_;
    std::array<std::int16_t,max_pending> pending_{};
    std::size_t count_=0;
    State state_=State::ready;
    std::optional<Anchor> anchor_;
    std::optional<Clock::time_point> last_time_;
    std::optional<std::uint32_t> ssrc_,next_stamp_;
    std::optional<std::uint16_t> next_seq_;
    static void wipe(std::int16_t* p,std::size_t n)noexcept{
        volatile std::int16_t* v=p;while(n--)*v++=0;
    }
    void clear()noexcept{wipe(pending_.data(),pending_.size());count_=0;anchor_.reset();}
    void terminal(State next,bool flush=true)noexcept{
        if(state_!=State::ready)return;
        state_=next;clear();
        if(flush)try{if(!sink_.reset())state_=State::failed;}catch(...){state_=State::failed;}
    }
    bool current(std::stop_token owner,std::uint64_t gen){
        if(owner!=token_)throw std::invalid_argument("PCM foreign owner");
        if(state_!=State::ready)return false;
        if(token_.stop_requested()){terminal(State::stopped);return false;}
        if(gen!=generation_){terminal(State::failed);return false;}
        return true;
    }
public:
    PcmPlayout(std::stop_token token,std::uint64_t generation,PcmMemorySink& sink):token_(token),generation_(generation),sink_(sink){
        if(!token_.stop_possible()||token_.stop_requested()||generation_==0)throw std::invalid_argument("PCM requires live exact owner");
    }
    ~PcmPlayout(){terminal(State::stopped);clear();} // sink must outlive the owner controller
    PcmPlayout(const PcmPlayout&)=delete;PcmPlayout& operator=(const PcmPlayout&)=delete;
    // Takes ownership of an actual decoded packet. Packet memory is wiped on
    // every path, including rejection; caller may have independent earlier copies.
    bool enqueue(rtp::G711Block&& b,std::stop_token owner,std::uint64_t gen,Clock::time_point now){
        struct Erase {rtp::G711Block& b;~Erase(){wipe(b.pcm.data(),b.pcm.size());b.pcm.clear();}} erase{b};
        if(!current(owner,gen))return false;
        if(b.pcm.empty()||b.pcm.size()>max_pending||(last_time_&&now<*last_time_)){
            terminal(State::failed);return false;
        }
        if(!ssrc_){
            if(!b.first||b.discontinuous()){terminal(State::failed);return false;}
        }else{
            auto gap=static_cast<std::uint16_t>(b.sequence-*next_seq_);
            auto stamp_gap=b.timestamp-*next_stamp_;
            if(b.first||b.ssrc!=*ssrc_||gap>3000||stamp_gap>480000||stamp_gap<gap||
               b.missing_packets!=gap||b.unobserved_samples!=stamp_gap){
                terminal(State::failed);return false;
            }
        }
        if(!anchor_||b.discontinuous()){
            clear();
            try{if(!sink_.reset()){terminal(State::failed,false);return false;}}catch(...){terminal(State::failed,false);return false;}
            if(!current(owner,gen))return false;
            anchor_=Anchor{b.timestamp,now};
        }
        if(b.pcm.size()>max_pending-count_){terminal(State::failed);return false;}
        std::copy(b.pcm.begin(),b.pcm.end(),pending_.begin()+count_);
        count_+=b.pcm.size();last_time_=now;ssrc_=b.ssrc;next_stamp_=b.timestamp+static_cast<std::uint32_t>(b.pcm.size());
        next_seq_=static_cast<std::uint16_t>(b.sequence+1);
        return current(owner,gen);
    }
    // One nonblocking attempt; no loops or manufactured silence. A cancelled
    // token revokes pending samples before any subsequent sink operation.
    std::size_t pump(std::stop_token owner,std::uint64_t gen){
        if(!current(owner,gen)||!count_)return 0;
        try{
            auto capacity=sink_.capacity();
            if(capacity>max_pending){terminal(State::failed);return 0;}
            if(!current(owner,gen)||!capacity)return 0;
            const auto offered=std::min(capacity,count_);
            auto written=sink_.write({pending_.data(),offered});
            if(written>offered){terminal(State::failed);return 0;}
            if(!current(owner,gen))return 0;
            // Exact prefix consumption; unaccepted suffix remains intact.
            for(std::size_t i=written;i<count_;++i)pending_[i-written]=pending_[i];
            wipe(pending_.data()+count_-written,written);count_-=written;return written;
        }catch(...){terminal(State::failed);return 0;}
    }
    void stop(std::stop_token owner,std::uint64_t gen){if(current(owner,gen))terminal(State::stopped);}
    std::size_t pending(std::stop_token owner,std::uint64_t gen){return current(owner,gen)?count_:0;}
    State state(std::stop_token owner,std::uint64_t gen){(void)current(owner,gen);return state_;}
    std::optional<Anchor> anchor(std::stop_token owner,std::uint64_t gen){return current(owner,gen)?anchor_:std::nullopt;}
};
}
