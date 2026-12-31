#include "contour/telnet_wire.hpp"
#include <stdexcept>
namespace contour::telnet {
namespace {
template<class C> void wipe(C& c) noexcept {for(auto& x:c){volatile auto* p=&x;*p=0;}}
template<class C> struct WipeOnFailure{C& c;bool active;~WipeOnFailure(){if(active)wipe(c);}};
}
namespace{constexpr std::uint8_t IAC=255,DONT=254,DO=253,WONT=252,WILL=251,SB=250,SE=240;}
void Decoder::data(Decoded& out,std::uint8_t b){
    if(cr_){cr_=false;if(b==0)return;if(b==10)return;}
    if(b==13){out.text.push_back(10);cr_=true;}
    else out.text.push_back(b);
}
void Decoder::clear() noexcept {state_=State::data;verb_=0;sub_count_=0;cr_=false;}
Decoded Decoder::feed(std::span<const std::uint8_t> bytes,bool sensitive){
    if(bytes.size()>65536)throw std::runtime_error("Telnet: входной блок слишком велик");Decoded out;WipeOnFailure text{out.text,sensitive};WipeOnFailure replies{out.replies,sensitive};if(sensitive){out.text.reserve(bytes.size());out.replies.reserve(bytes.size()+3);}
    for(auto b:bytes)switch(state_){
        case State::data:if(b==IAC)state_=State::iac;else data(out,b);break;
        case State::iac:
            if(b==IAC){data(out,b);state_=State::data;}
            else if(b==WILL||b==WONT||b==DO||b==DONT){verb_=b;state_=State::option;}
            else if(b==SB){sub_count_=0;state_=State::sub;}
            else state_=State::data;break;
        case State::option:
            // No terminal/environment options are enabled. Never send credentials/environment.
            if(verb_==WILL)out.replies.insert(out.replies.end(),{IAC,DONT,b});
            else if(verb_==DO)out.replies.insert(out.replies.end(),{IAC,WONT,b});
            state_=State::data;break;
        case State::sub:if(++sub_count_>8192)throw std::runtime_error("Telnet: предел согласования");if(b==IAC)state_=State::sub_iac;break;
        case State::sub_iac:
            if(++sub_count_>8192)throw std::runtime_error("Telnet: предел согласования");
            if(b==SE)state_=State::data;else state_=State::sub;break;
    }text.active=replies.active=false;return out;
}
namespace{
void escaped(std::string& out,std::uint8_t b){const char* hex="0123456789ABCDEF";out+="\\x";out.push_back(hex[b>>4]);out.push_back(hex[b&15]);}
}
void TerminalText::byte(std::string& out,std::uint8_t b){
    if(raw_cr_){raw_cr_=false;if(b==10)return;}
    if(utf_want_){
        if((b&0xc0)==0x80){utf_[utf_len_++]=b;if(utf_len_<utf_want_)return;
            unsigned cp=utf_[0]&((1u<<(7-utf_want_))-1);
            for(std::size_t i=1;i<utf_len_;++i)cp=(cp<<6)|(utf_[i]&63);
            bool valid=!(utf_want_==2&&cp<0x80)&&!(utf_want_==3&&cp<0x800)&&!(utf_want_==4&&cp<0x10000)&&cp<=0x10ffff&&!(cp>=0xd800&&cp<=0xdfff)&&!(cp>=0x80&&cp<=0x9f)&&!(cp>=0x202a&&cp<=0x202e)&&!(cp>=0x2066&&cp<=0x2069);
            for(std::size_t i=0;i<utf_len_;++i){if(valid)out.push_back(static_cast<char>(utf_[i]));else escaped(out,utf_[i]);}
            utf_len_=utf_want_=0;return;
        }
        for(std::size_t i=0;i<utf_len_;++i)escaped(out,utf_[i]);utf_len_=utf_want_=0;
    }
    if(b<128){if(b==10||b==9||(b>=32&&b<127))out.push_back(static_cast<char>(b));else if(b==13){out.push_back('\n');raw_cr_=true;}else escaped(out,b);return;}
    if(b>=0xc2&&b<=0xdf)utf_want_=2;else if(b>=0xe0&&b<=0xef)utf_want_=3;else if(b>=0xf0&&b<=0xf4)utf_want_=4;else{escaped(out,b);return;}
    utf_[0]=b;utf_len_=1;
}
void TerminalText::clear() noexcept {wipe(utf_);utf_len_=utf_want_=0;escape_=Escape::none;escape_count_=0;raw_cr_=false;}
std::string TerminalText::feed(std::span<const std::uint8_t> b,bool sensitive){
    if(b.size()>65536)throw std::runtime_error("Консоль: входной блок слишком велик");std::string out;WipeOnFailure guard{out,sensitive};if(sensitive)out.reserve((b.size()+4)*4);
    for(auto x:b){
        if(escape_==Escape::none){if(x==0x1b){if(sensitive){for(std::size_t i=0;i<utf_len_;++i)escaped(out,utf_[i]);wipe(utf_);utf_len_=utf_want_=0;}else out+=finish();escape_=Escape::esc;escape_count_=0;}else byte(out,x);continue;}
        if(++escape_count_>4096)throw std::runtime_error("Консоль: слишком длинная управляющая последовательность");
        switch(escape_){
            case Escape::esc:if(x=='[')escape_=Escape::csi;else if(x==']')escape_=Escape::osc;else if(x>=0x40&&x<=0x5f)escape_=Escape::none;else{escape_=Escape::none;escaped(out,0x1b);byte(out,x);}break;
            case Escape::csi:if(x>=0x40&&x<=0x7e)escape_=Escape::none;else if(x<0x20||x>0x3f){escape_=Escape::none;escaped(out,x);}break;
            case Escape::osc:if(x==7)escape_=Escape::none;else if(x==0x1b)escape_=Escape::osc_esc;break;
            case Escape::osc_esc:if(x=='\\')escape_=Escape::none;else escape_=Escape::osc;break;
            case Escape::none:break;
        }
    }guard.active=false;return out;
}
std::string TerminalText::finish(){std::string out;for(std::size_t i=0;i<utf_len_;++i)escaped(out,utf_[i]);utf_len_=utf_want_=0;return out;}
Bytes line(std::string_view text){
    if(text.size()>4096)throw std::runtime_error("Telnet: строка больше 4096 байт");
    for(unsigned char b:text)if((b<32&&b!=9)||b==127)throw std::runtime_error("Telnet: только одна строка без управляющих символов");
    Bytes out;out.reserve(text.size()*2+2);for(unsigned char b:text){
        out.push_back(b);if(b==IAC)out.push_back(b);
    }out.push_back(13);out.push_back(10);return out;
}
}
