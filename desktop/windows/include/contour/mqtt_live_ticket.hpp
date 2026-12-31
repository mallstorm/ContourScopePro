#pragma once
#include "contour/ssh_live_ticket.hpp"
namespace contour {
using MqttLiveTicket=SshLiveTicket;
inline bool mqtt_live_native_current(bool active,bool client,bool lease,bool revoked,bool generation)noexcept{return !active||(client&&lease&&!revoked&&generation);}
inline bool mqtt_live_send_allowed(bool current,bool owner,bool active,bool generation,bool connected,bool occupied,bool consent,bool blank)noexcept{return current&&owner&&active&&generation&&connected&&!occupied&&consent&&blank;}
inline bool mqtt_live_serial_matches(std::uint64_t submitted,std::uint64_t observed)noexcept{return submitted==observed;}
inline bool mqtt_live_control_matches(bool owner,bool hwnd,bool parent,bool id,bool property)noexcept{return owner&&hwnd&&parent&&id&&property;}
}
