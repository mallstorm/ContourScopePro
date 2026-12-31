#pragma once
#include "contour/ssh_live_ticket.hpp"
namespace contour {
enum class ConsoleLiveMode {unspecified,plain,tls};
using ConsoleLiveTicket=SshLiveTicket;
inline bool console_live_native_current(bool active,bool client,bool lease,bool revoked,bool generation)noexcept{
    return !active||(client&&lease&&!revoked&&generation);
}
inline bool console_live_send_allowed(bool current,bool same_owner,bool active,bool same_generation,bool connected,bool occupied,bool consent,bool blank_edit)noexcept{
    return current&&same_owner&&active&&same_generation&&connected&&!occupied&&consent&&blank_edit;
}
inline bool console_live_control_matches(bool owner,bool hwnd,bool parent,bool id,bool property)noexcept{
    return owner&&hwnd&&parent&&id&&property;
}
}
