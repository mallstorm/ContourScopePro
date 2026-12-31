#pragma once
#include <atomic>
#include <cstdint>
#include <limits>
#include <string_view>
namespace contour {
// One declaration lifetime, distinct one-use operations. Only the UI owns
// transitions; the native owner checks the exact atomic operation serial.
class SnmpLiveTicket {
    // even >=2 idle, odd >=3 active, zero sticky revoked.
    std::atomic_uint64_t serial_{2};
    const std::uint64_t expires_;
    bool time_valid(std::uint64_t now)const noexcept{return expires_>1&&now<=expires_;}
public:
    explicit SnmpLiveTicket(std::uint64_t expires)noexcept:expires_(expires){}
    bool valid(std::uint64_t now)const noexcept{return time_valid(now)&&serial_.load()!=0;}
    std::uint64_t idle_serial(std::uint64_t now)const noexcept{
        const auto s=serial_.load();return time_valid(now)&&s&&!(s&1)?s:0;
    }
    std::uint64_t begin(std::uint64_t expected,std::uint64_t now)noexcept{
        if(!time_valid(now)||!expected||(expected&1)||expected>=(std::numeric_limits<std::uint64_t>::max)()-1)return 0;
        const auto op=expected+1;return serial_.compare_exchange_strong(expected,op)?op:0;
    }
    bool active(std::uint64_t operation,std::uint64_t now)const noexcept{return (operation&1)&&time_valid(now)&&serial_.load()==operation;}
    bool finish(std::uint64_t operation,std::uint64_t now)noexcept{
        if(!time_valid(now)||!(operation&1)||operation==(std::numeric_limits<std::uint64_t>::max)())return false;
        return serial_.compare_exchange_strong(operation,operation+1);
    }
    void revoke()noexcept{serial_.store(0);}
};
inline bool snmp_live_community_valid(std::string_view word)noexcept{
    if(word.empty()||word.size()>128)return false;
    for(unsigned char c:word)if(c<32||c==127)return false;
    return true;
}
inline bool snmp_live_finish_allowed(bool same_owner,bool same_report,bool same_operation,bool visible_current,bool stop_requested,bool native_cancelled)noexcept{
    return same_owner&&same_report&&same_operation&&visible_current&&!stop_requested&&!native_cancelled;
}
// Exact tracked result controls only: recycled HWND, foreign owner/property,
// changed control ID or different viewport must never be cleared.
inline bool snmp_live_result_control_matches(bool owner_present,bool live_window,bool same_parent,bool same_id,bool same_property)noexcept{
    return owner_present&&live_window&&same_parent&&same_id&&same_property;
}
inline bool snmp_live_rows_allowed(bool exact_finish,bool complete,bool capped,bool lease_present,bool lease_revoked)noexcept{
    return exact_finish&&(complete!=capped)&&lease_present&&!lease_revoked;
}
}
