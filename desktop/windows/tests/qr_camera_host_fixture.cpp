#include "../src/qr_camera_host_wire.hpp"
#include <thread>
using namespace contour;using namespace contour::qr_host_wire;
namespace {
constexpr std::array<std::string_view,25> qr={
    "1111111001000010001111111",
    "1000001011011001001000001",
    "1011101001110010101011101",
    "1011101011010100001011101",
    "1011101000101110001011101",
    "1000001010100101001000001",
    "1111111010101010101111111",
    "0000000000001001000000000",
    "1111101111101101110101010",
    "1111010111000010010001000",
    "1000001101011101001110111",
    "1001100111110000111110010",
    "0001111001010100001011110",
    "1111100100101010010001100",
    "1010101011000101001110111",
    "1001010111101011000110010",
    "1001111101001101111110101",
    "0000000010100010100011010",
    "1111111010111010101010111",
    "1000001001110001100011001",
    "1011101011111101111110100",
    "1011101011101011101010011",
    "1011101010101010110000001",
    "1000001010110011111011001",
    "1111111010100101010010111"
};

QrCameraFrame owned_frame(){
    QrCameraFrame f;f.width=f.height=(qr.size()+8)*6;f.luminance.assign(static_cast<size_t>(f.width)*f.height,255);
    for(unsigned y=0;y<f.height;++y)for(unsigned x=0;x<f.width;++x){const int mx=static_cast<int>(x/6)-4,my=static_cast<int>(y/6)-4;if(mx>=0&&my>=0&&mx<static_cast<int>(qr.size())&&my<static_cast<int>(qr.size())&&qr[my][mx]=='1')f.luminance[static_cast<size_t>(y)*f.width+x]=0;}return f;
}
}
int wmain(int argc,wchar_t** argv){
    try{
        auto handles=child_handles(argc,argv);auto request=read_request(handles.input);std::uint32_t sequence=0;
        auto publish=[&](Kind k,Bytes b){return send(handles.output,k,++sequence,request.nonce,b.v);};
        if(request.kind==Kind::list){if(!publish(Kind::devices,devices_payload({{L"owned-success",L"Owned fixture only"},{L"owned-hang",L"Owned hung fixture"}}))||!publish(Kind::done,done_payload(Done::ok)))return 2;return 0;}
        if(request.id==L"owned-bad"){auto h=header(Kind::preview,1,1,request.nonce);h[12]=0xff;h[13]=0xff;h[14]=0xff;h[15]=0x7f;sync_write(handles.output,h);return 0;}
        if(request.id==L"owned-wrong-dimensions"){Bytes bad;put32(bad.v,1281);put32(bad.v,1);bad.v.push_back(0);publish(Kind::preview,std::move(bad));return 0;}
        auto frame=owned_frame();if(!publish(Kind::preview,frame_payload(frame)))return 2;
        if(request.id==L"owned-hang"){Sleep(INFINITE);return 2;} // fixture only, exact supervisor must kill its own job
        if(request.id==L"owned-late")WaitForSingleObject(handles.stop,5000);
        else Sleep(300);
        auto result=decode_qr_luminance(frame.luminance,frame.width,frame.height);struct Wipe{QrScanResult& r;~Wipe(){clear_qr_result(r);}} wipe{result};
        if(result.hits.size()!=1||!publish(Kind::result,result_payload(result)))return 2;
        if(request.id==L"owned-pending")WaitForSingleObject(handles.stop,5000);
        if(request.id==L"owned-sequence"){auto p=done_payload(Done::ok);send(handles.output,Kind::done,sequence+2,request.nonce,p.v);return 0;}
        if(request.id==L"owned-replay"){auto stale=request.nonce;stale[0]^=1;auto p=done_payload(Done::ok);send(handles.output,Kind::done,++sequence,stale,p.v);return 0;}
        if(!publish(Kind::done,done_payload(Done::ok)))return 2;
        if(request.id==L"owned-postdone")publish(Kind::preview,frame_payload(frame));
        return 0;
    }catch(...){return 2;}
}
