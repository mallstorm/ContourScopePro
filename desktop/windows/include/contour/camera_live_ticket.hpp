#pragma once
#include "contour/ssh_live_ticket.hpp"
#include <string_view>
namespace contour {
enum class CameraLiveMode {unspecified,none,digest};
inline bool camera_live_credentials_valid(CameraLiveMode mode,std::string_view user,std::string_view password)noexcept{
    if(mode==CameraLiveMode::none)return user.empty()&&password.empty();
    if(mode!=CameraLiveMode::digest||user.empty()||user.size()>256||password.size()>4096)return false;
    for(unsigned char c:user)if(c<32||c>=127||c==':')return false;
    for(unsigned char c:password)if(c<32||c==127)return false;
    return true;
}
inline bool camera_live_native_current(bool active,bool client,bool lease,bool revoked,bool generation)noexcept{return !active||(client&&lease&&!revoked&&generation);}
inline bool camera_live_paint_allowed(bool same_surface,bool same_owner,bool visible_current,bool active,bool lease_present,bool lease_revoked,bool generation,bool playing,bool frame)noexcept{
    return same_surface&&same_owner&&visible_current&&active&&lease_present&&!lease_revoked&&generation&&playing&&frame;
}
using CameraLiveTicket=SshLiveTicket;
}
