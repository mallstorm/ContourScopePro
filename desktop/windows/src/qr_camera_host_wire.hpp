#pragma once
// Internal private-handle QR protocol; never written to a file or log.
// Nonce correlates one connected session; not caller authentication or a privilege
// boundary against arbitrary code running as the same user. The actual UI must
// require an explicit selected device and Start; Windows camera policy still applies.
#include <windows.h>
#include "contour/qr_camera_win.hpp"
#include <array>
#include <algorithm>
#include <limits>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>
namespace contour::qr_host_wire {
using Byte=std::uint8_t;
using Nonce=std::array<Byte,16>;
constexpr std::size_t max_payload=1024*1024,header_size=36,max_text=16384,max_device_chars=4096,max_devices=64;
constexpr std::uint32_t magic=0x31525143; // CQR1
enum class Kind:std::uint32_t{list=1,scan=2,devices=3,preview=4,result=5,done=6};
enum class Done:std::uint32_t{ok=1,empty=2,unavailable=3,failed=4,cancelled=5};
inline void require(bool ok){if(!ok)throw std::runtime_error("Некорректный обмен локального QR-модуля");}
struct Bytes{
    std::vector<Byte> v;
    Bytes()=default;Bytes(const Bytes&)=delete;Bytes& operator=(const Bytes&)=delete;
    Bytes(Bytes&&)noexcept=default;
    Bytes& operator=(Bytes&& rhs)noexcept{if(this!=&rhs){wipe();v=std::move(rhs.v);}return *this;}
    ~Bytes(){wipe();}
    void wipe()noexcept{if(!v.empty())SecureZeroMemory(v.data(),v.size());v.clear();}
};
inline void put32(std::vector<Byte>& v,std::uint32_t n){for(unsigned k=0;k<4;++k)v.push_back(static_cast<Byte>(n>>(8*k)));}
inline std::uint32_t get32(std::span<const Byte> b,size_t at){require(at<=b.size()&&b.size()-at>=4);std::uint32_t n=0;for(unsigned k=0;k<4;++k)n|=static_cast<std::uint32_t>(b[at+k])<<(8*k);return n;}
struct Header{Kind kind;std::uint32_t size,sequence;Nonce nonce;};
inline std::array<Byte,header_size> header(Kind kind,std::size_t size,std::uint32_t seq,const Nonce& nonce){
    require(size<=max_payload&&seq);std::array<Byte,header_size> b{};auto put=[&](size_t p,std::uint32_t n){for(unsigned k=0;k<4;++k)b[p+k]=static_cast<Byte>(n>>(k*8));};
    put(0,magic);put(4,1);put(8,static_cast<std::uint32_t>(kind));put(12,static_cast<std::uint32_t>(size));put(16,seq);std::copy(nonce.begin(),nonce.end(),b.begin()+20);return b;
}
inline Header parse_header(std::span<const Byte> b){
    require(b.size()==header_size&&get32(b,0)==magic&&get32(b,4)==1);auto k=get32(b,8),n=get32(b,12),seq=get32(b,16);
    require(k>=1&&k<=6&&n<=max_payload&&seq);Header h{static_cast<Kind>(k),n,seq,{}};std::copy_n(b.begin()+20,16,h.nonce.begin());return h;
}
inline void put_wide(std::vector<Byte>& b,std::wstring_view s){
    require(s.size()<=max_device_chars&&s.find(L'\0')==std::wstring_view::npos&&b.size()+4+s.size()*2<=max_payload);put32(b,static_cast<std::uint32_t>(s.size()));
    for(wchar_t c:s){b.push_back(static_cast<Byte>(c));b.push_back(static_cast<Byte>(static_cast<unsigned>(c)>>8));}
}
inline std::wstring take_wide(std::span<const Byte> b,std::size_t& at){
    auto n=get32(b,at);at+=4;require(n<=max_device_chars&&at<=b.size()&&n<=(b.size()-at)/2);std::wstring s;struct Clear{std::wstring& s;bool release=false;~Clear(){if(!release)wipe_qr_device_text(s);}} clear{s};s.reserve(n);
    for(std::uint32_t i=0;i<n;++i){auto c=static_cast<wchar_t>(static_cast<unsigned>(b[at])|(static_cast<unsigned>(b[at+1])<<8));at+=2;require(c!=0);s.push_back(c);}clear.release=true;return s;
}
inline Bytes request(Kind kind,std::wstring_view id){Bytes p;require(kind==Kind::list?id.empty():kind==Kind::scan&&!id.empty());if(kind==Kind::scan)put_wide(p.v,id);return p;}
inline std::wstring request_id(Kind kind,std::span<const Byte> b){if(kind==Kind::list){require(b.empty());return {};}require(kind==Kind::scan);std::size_t at=0;auto id=take_wide(b,at);if(id.empty()||at!=b.size()){wipe_qr_device_text(id);require(false);}return id;}
inline Bytes devices_payload(const std::vector<QrCameraDevice>& devices){Bytes p;require(devices.size()<=max_devices);put32(p.v,static_cast<std::uint32_t>(devices.size()));for(const auto& d:devices){require(!d.id.empty()&&!d.label.empty());put_wide(p.v,d.id);put_wide(p.v,d.label);}return p;}
inline std::vector<QrCameraDevice> parse_devices(std::span<const Byte> b){
    auto n=get32(b,0);require(n<=max_devices);std::size_t at=4;std::vector<QrCameraDevice> out;out.reserve(n);
    for(std::uint32_t i=0;i<n;++i){auto id=take_wide(b,at);struct Clear{std::wstring& s;~Clear(){wipe_qr_device_text(s);}} clear_id{id};auto label=take_wide(b,at);Clear clear_label{label};require(!id.empty()&&!label.empty()&&std::none_of(out.begin(),out.end(),[&](const auto& d){return d.id==id;}));out.emplace_back(id,label);}require(at==b.size());return out;
}
inline Bytes frame_payload(const QrCameraFrame& frame){Bytes p;require(frame.width&&frame.height&&frame.width<=1280&&frame.height<=720&&frame.luminance.size()==static_cast<size_t>(frame.width)*frame.height);p.v.reserve(8+frame.luminance.size());put32(p.v,frame.width);put32(p.v,frame.height);p.v.insert(p.v.end(),frame.luminance.begin(),frame.luminance.end());return p;}
inline QrCameraFrame parse_frame(std::span<const Byte> b){
    auto w=get32(b,0),h=get32(b,4);require(w&&h&&w<=1280&&h<=720&&b.size()==8+static_cast<size_t>(w)*h);QrCameraFrame frame;frame.width=w;frame.height=h;frame.luminance.assign(b.begin()+8,b.end());return frame;
}
inline bool valid_text(std::string_view s){return !s.empty()&&s.size()<=max_text&&std::none_of(s.begin(),s.end(),[](unsigned char c){return c==127||(c<32&&c!='\r'&&c!='\n'&&c!='\t');})&&MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),static_cast<int>(s.size()),nullptr,0)>0;}
inline bool valid_format(std::string_view s){return !s.empty()&&s.size()<=32&&std::all_of(s.begin(),s.end(),[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c==' '||c=='_';});}
inline Bytes result_payload(const QrScanResult& result){
    Bytes p;require(result.hits.size()==1);const auto& h=result.hits.front();require(valid_format(h.format)&&valid_text(h.text));p.v.reserve(12+h.format.size()+h.text.size());put32(p.v,result.skipped);put32(p.v,static_cast<std::uint32_t>(h.format.size()));put32(p.v,static_cast<std::uint32_t>(h.text.size()));p.v.insert(p.v.end(),h.format.begin(),h.format.end());p.v.insert(p.v.end(),h.text.begin(),h.text.end());return p;
}
inline QrScanResult parse_result(std::span<const Byte> b){
    auto skipped=get32(b,0),fmt=get32(b,4),text=get32(b,8);require(skipped<=16&&fmt<=32&&text<=max_text&&b.size()==12+static_cast<size_t>(fmt)+text);
    std::string_view f(reinterpret_cast<const char*>(b.data()+12),fmt),t(reinterpret_cast<const char*>(b.data()+12+fmt),text);require(valid_format(f)&&valid_text(t));QrScanResult out;out.skipped=skipped;std::string value(t);struct Wipe{std::string& v;~Wipe(){if(!v.empty())SecureZeroMemory(v.data(),v.size());}} wipe{value};out.hits.reserve(1);out.hits.push_back({std::string(f),std::move(value)});return out;
}
inline Bytes done_payload(Done value){Bytes p;put32(p.v,static_cast<std::uint32_t>(value));return p;}
inline Done parse_done(std::span<const Byte> b){require(b.size()==4);auto n=get32(b,0);require(n>=1&&n<=5);return static_cast<Done>(n);}
inline bool sync_write(HANDLE pipe,std::span<const Byte> b){for(size_t at=0;at<b.size();){DWORD n=0;if(!WriteFile(pipe,b.data()+at,static_cast<DWORD>(std::min<size_t>(b.size()-at,65536)),&n,nullptr)||!n)return false;at+=n;}return true;}
inline bool sync_read(HANDLE pipe,std::span<Byte> b){for(size_t at=0;at<b.size();){DWORD n=0;if(!ReadFile(pipe,b.data()+at,static_cast<DWORD>(std::min<size_t>(b.size()-at,65536)),&n,nullptr)||!n)return false;at+=n;}return true;}
inline bool send(HANDLE pipe,Kind kind,std::uint32_t sequence,const Nonce& nonce,std::span<const Byte> p){auto h=header(kind,p.size(),sequence,nonce);return sync_write(pipe,h)&&sync_write(pipe,p);}
struct Request{Kind kind;Nonce nonce;std::wstring id;~Request(){wipe_qr_device_text(id);}};
inline Request read_request(HANDLE pipe){std::array<Byte,header_size> h{};require(sync_read(pipe,h));auto parsed=parse_header(h);require(parsed.sequence==1&&std::any_of(parsed.nonce.begin(),parsed.nonce.end(),[](Byte b){return b!=0;})&&(parsed.kind==Kind::list||parsed.kind==Kind::scan)&&parsed.size<=4+max_device_chars*2);Bytes p;p.v.resize(parsed.size);require(sync_read(pipe,p.v));return {parsed.kind,parsed.nonce,request_id(parsed.kind,p.v)};}
inline HANDLE handle_arg(const wchar_t* raw){if(!raw||!*raw)return nullptr;std::uintptr_t n=0;for(auto p=raw;*p;++p){if(*p<L'0'||*p>L'9'||n>((std::numeric_limits<std::uintptr_t>::max)()-static_cast<unsigned>(*p-L'0'))/10)return nullptr;n=n*10+static_cast<unsigned>(*p-L'0');}return reinterpret_cast<HANDLE>(n);}
struct ChildHandles{HANDLE input{},output{},stop{};};
inline ChildHandles child_handles(int argc,wchar_t** argv){
    require(argc==5&&std::wstring_view(argv[1])==L"--contour-qr-private-v1");ChildHandles h{handle_arg(argv[2]),handle_arg(argv[3]),handle_arg(argv[4])};
    require(h.input&&h.output&&h.stop&&h.input!=h.output&&h.input!=h.stop&&h.output!=h.stop&&GetFileType(h.input)==FILE_TYPE_PIPE&&GetFileType(h.output)==FILE_TYPE_PIPE&&WaitForSingleObject(h.stop,0)==WAIT_TIMEOUT);DWORD flags=0;
    for(auto value:{h.input,h.output,h.stop})require(GetHandleInformation(value,&flags)&&(flags&HANDLE_FLAG_INHERIT));
    ULONG first=0,second=0;require(GetNamedPipeServerProcessId(h.input,&first)&&GetNamedPipeServerProcessId(h.output,&second)&&first&&first==second&&first!=GetCurrentProcessId());return h;
}
}
