#include "contour/media.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
using namespace contour;
int main(){int count=0;auto check=[&](bool ok,const char* why){++count;if(!ok)throw std::runtime_error(why);};
try{
 MediaState m;check(!m.playable(),"empty is not playable");m.begin();auto generation=m.generation;check(m.phase==MediaPhase::opening&&m.ticking(),"open awaits real callback with bounded watchdog");
 check(!m.event(generation-1,MediaEvent::playing),"stale callback ignored");check(m.phase==MediaPhase::opening,"stale cannot advance state");
 check(m.event(generation,MediaEvent::ready)&&m.playable(),"CANPLAY enables play");check(!m.first_frame,"CANPLAY does not prove first frame");
 m.phase=MediaPhase::starting;check(m.ticking(),"play request waits native PLAYING");m.event(generation,MediaEvent::playing);check(m.phase==MediaPhase::playing,"PLAYING observed");check(!m.first_frame,"PLAYING does not prove first frame");
 m.event(generation,MediaEvent::first_frame);check(m.first_frame,"only native first frame event proves frame");
 m.clock(3,10);check(m.position==3&&m.duration==10,"native clock");m.clock(-2,10);check(m.position==0,"negative clock");m.clock(20,10);check(m.position==10,"clock duration bound");m.clock(std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::infinity());check(m.position==0&&m.duration==0,"nonfinite clock");
 m.remote=true;m.clock(50,std::numeric_limits<double>::infinity());check(m.position==50&&m.duration==0,"live stream clock without invented duration");m.remote=false;
 m.event(generation,MediaEvent::paused);check(m.phase==MediaPhase::paused&&!m.ticking(),"paused no polling timer");m.event(generation,MediaEvent::seeking);check(m.ticking(),"seeking polls");m.event(generation,MediaEvent::ended);check(m.phase==MediaPhase::ended&&m.playable(),"ended can replay");
 m.begin();check(!m.first_frame&&m.phase==MediaPhase::opening,"new file clears old observation");check(!m.event(generation,MediaEvent::failed),"old file error ignored");m.event(m.generation,MediaEvent::failed);check(!m.playable(),"decoder failure disables play");check(!m.event(m.generation,MediaEvent::playing),"late PLAYING cannot revive failure");
 m.close();check(!m.event(m.generation,MediaEvent::ready),"closed ignores callbacks");check(m.phase==MediaPhase::closed&&!m.has_video,"closed clears session");
 std::vector<unsigned char> wav(44);auto put=[&](int p,const char* value){for(int i=0;value[i];++i)wav[p+i]=static_cast<unsigned char>(value[i]);};put(0,"RIFF");wav[4]=36;put(8,"WAVE");
 check(media_container(".wav",wav,44)=="audio/wav","WAV signature");
 auto reject=[&](auto action,const char* reason){bool bad=false;try{action();}catch(const std::invalid_argument&){bad=true;}check(bad,reason);};
 reject([&]{media_container(".mp4",wav,44);},"extension mismatch");reject([&]{media_container(".m3u",wav,44);},"playlist unsupported");reject([&]{media_container(".wav",wav,43);},"truncated RIFF");reject([&]{media_container(".wav",wav,2ull*1024*1024*1024+1);},"file budget");reject([&]{media_container(".wav",std::span<const unsigned char>(wav).first(8),44);},"short prefix");
 std::vector<unsigned char> mp4(16);mp4[3]=16;mp4[4]='f';mp4[5]='t';mp4[6]='y';mp4[7]='p';check(media_container(".mp4",mp4,16)=="video/mp4","MP4 ftyp");mp4[3]=99;reject([&]{media_container(".mp4",mp4,16);},"MP4 box beyond file");
 std::vector<unsigned char> mp3(12);mp3[0]='I';mp3[1]='D';mp3[2]='3';mp3[3]=4;check(media_container(".mp3",mp3,12)=="audio/mpeg","ID3 MP3 candidate");mp3[6]=128;reject([&]{media_container(".mp3",mp3,12);},"invalid ID3 synchsafe size");mp3[6]=0;mp3[9]=127;reject([&]{media_container(".mp3",mp3,12);},"truncated ID3");
 std::vector<unsigned char> ts(564,0xff);for(int offset:{0,188,376}){ts[offset]=0x47;ts[offset+1]=0x1f;ts[offset+2]=0xff;ts[offset+3]=0x10;}
 check(media_container(".ts",ts,564)=="video/mp2t","Clear MPEG-TS local preview");
 reject([&]{media_container(".ts",ts,565);},"TS truncated file");ts[3]|=0x80;reject([&]{media_container(".ts",ts,564);},"Scrambled transport");
 std::vector<unsigned char> text(44,'x');reject([&]{media_container(".mp4",text,44);},"text is not media");
 // Deterministic malformed prefixes exercise all bounded readers with ASan/UBSan.
 unsigned seed=0x435350;for(int trial=0;trial<4096;++trial){std::vector<unsigned char> prefix(static_cast<std::size_t>(trial%129));for(auto& c:prefix){seed=seed*1664525u+1013904223u;c=static_cast<unsigned char>(seed>>24);}auto ext=trial%3==0?".wav":trial%3==1?".mp3":".mp4";try{(void)media_container(ext,prefix,static_cast<std::uint64_t>(trial));}catch(const std::invalid_argument&){} }
 std::cout<<"PASS "<<count<<" media lifecycle/container assertions + 4096 malformed-prefix cases (no decoding claimed)\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<"\n";return 1;}}
