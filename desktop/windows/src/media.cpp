#include "contour/media.hpp"
#include "contour/stream_probe.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace contour {
void MediaState::begin(){++generation;phase=MediaPhase::opening;position=duration=0;first_frame=has_audio=has_video=remote=false;error.clear();}
void MediaState::close(){++generation;phase=MediaPhase::closed;position=duration=0;first_frame=has_audio=has_video=remote=false;error.clear();}
bool MediaState::playable()const{return phase==MediaPhase::ready||phase==MediaPhase::paused||phase==MediaPhase::playing||phase==MediaPhase::ended;}
bool MediaState::ticking()const{return phase==MediaPhase::opening||phase==MediaPhase::playing||phase==MediaPhase::starting||phase==MediaPhase::seeking;}
bool MediaState::event(std::uint64_t source,MediaEvent event){
    if(source!=generation||phase==MediaPhase::empty||phase==MediaPhase::closed||phase==MediaPhase::failed||phase==MediaPhase::unavailable)return false;
    switch(event){
    case MediaEvent::ready:if(phase==MediaPhase::opening)phase=MediaPhase::ready;break;
    case MediaEvent::playing:phase=MediaPhase::playing;break;
    case MediaEvent::paused:if(phase!=MediaPhase::opening&&phase!=MediaPhase::ended)phase=MediaPhase::paused;break;
    case MediaEvent::seeking:phase=MediaPhase::seeking;break;
    case MediaEvent::seeked:break; // Native GetPaused determines the settled state.
    case MediaEvent::ended:phase=MediaPhase::ended;break;
    case MediaEvent::first_frame:first_frame=true;break;
    case MediaEvent::failed:phase=MediaPhase::failed;break;
    }return true;
}
void MediaState::clock(double time,double length){
    duration=std::isfinite(length)&&length>0?length:0;
    position=std::isfinite(time)?std::clamp(time,0.0,duration>0?duration:(remote?359999999.0:0.0)):0;
}
std::string media_phase_name(MediaPhase p){
    switch(p){case MediaPhase::empty:return "Файл не выбран";case MediaPhase::opening:return "Открытие";case MediaPhase::ready:return "Готов к запуску";case MediaPhase::starting:return "Запуск";case MediaPhase::playing:return "Воспроизведение";case MediaPhase::paused:return "Пауза";case MediaPhase::seeking:return "Перемотка";case MediaPhase::ended:return "Завершено";case MediaPhase::failed:return "Ошибка";case MediaPhase::unavailable:return "Media Foundation недоступна";case MediaPhase::closed:return "Файл закрыт";}return "Неизвестно";
}
std::string media_container(std::string_view ext,std::span<const unsigned char> b,std::uint64_t size){
    if(size<12||size>2ull*1024*1024*1024||b.size()<12)throw std::invalid_argument("Media size: 12 bytes .. 2 GiB");
    auto match=[&](std::size_t p,std::string_view s){return p+s.size()<=b.size()&&std::equal(s.begin(),s.end(),b.begin()+p);};
    auto le=[&](std::size_t p){return static_cast<std::uint32_t>(b[p])|(static_cast<std::uint32_t>(b[p+1])<<8)|(static_cast<std::uint32_t>(b[p+2])<<16)|(static_cast<std::uint32_t>(b[p+3])<<24);};
    if(ext==".wav"&&match(0,"RIFF")&&match(8,"WAVE")){
        const auto end=static_cast<std::uint64_t>(le(4))+8;if(end>size||end<44)throw std::invalid_argument("Truncated WAV container");
        return "audio/wav";
    }
    if(ext==".mp4"&&match(4,"ftyp")){
        auto box=(static_cast<std::uint32_t>(b[0])<<24)|(static_cast<std::uint32_t>(b[1])<<16)|(static_cast<std::uint32_t>(b[2])<<8)|b[3];
        if(box<16||box>size)throw std::invalid_argument("Invalid MP4 file-type box");return "video/mp4";
    }
    if(ext==".ts"){
        auto aligned=b.size()-b.size()%ts_packet_size;if(size%ts_packet_size||aligned<3*ts_packet_size||!complete_clear_ts(b.first(aligned)))throw std::invalid_argument("Повреждённый или защищённый MPEG-TS");return "video/mp2t";
    }
    if(ext==".mp3"){
        if(match(0,"ID3")){
            if(b[3]<2||b[3]>4||b[4]==255)throw std::invalid_argument("Invalid ID3 version");
            std::uint32_t tag=0;for(int i=6;i<10;++i){if(b[i]&128)throw std::invalid_argument("Invalid ID3 size");tag=(tag<<7)|b[i];}
            if(static_cast<std::uint64_t>(tag)+10>size)throw std::invalid_argument("Truncated ID3 tag");return "audio/mpeg";
        }
        if(b[0]==255&&(b[1]&0xe0)==0xe0&&(b[1]&0x18)!=8&&(b[1]&6)!=0&&(b[2]&0xf0)!=0&&(b[2]&0xf0)!=0xf0&&(b[2]&0x0c)!=0x0c)return "audio/mpeg";
    }
    throw std::invalid_argument("Choose a local WAV, MP3, MP4 or TS with a matching container signature; playlists are unsupported");
}
}
