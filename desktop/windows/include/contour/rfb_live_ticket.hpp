#pragma once
#include "contour/ssh_live_ticket.hpp"
#include <string_view>
namespace contour {
enum class RfbLiveMode { unspecified, none, classic };
inline bool rfb_live_credentials_valid(RfbLiveMode mode,std::string_view password)noexcept{
    if(mode==RfbLiveMode::none)return password.empty();
    if(mode!=RfbLiveMode::classic||password.empty()||password.size()>8)return false;
    for(unsigned char c:password)if(c<32||c>126)return false;
    return true;
}
inline bool rfb_live_paint_allowed(bool same_surface,bool same_owner,bool visible_current,bool active,bool lease_present,bool lease_revoked,bool ready,bool frame,bool control)noexcept{
    return same_surface&&same_owner&&visible_current&&active&&lease_present&&!lease_revoked&&ready&&frame&&!control;
}
using RfbLiveTicket=SshLiveTicket; // same immutable one-use declaration deadline
}
