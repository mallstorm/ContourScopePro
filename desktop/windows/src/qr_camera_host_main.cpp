#include "qr_camera_host_wire.hpp"
#include <thread>
#include <stop_token>
using namespace contour;
using namespace contour::qr_host_wire;
int wmain(int argc,wchar_t** argv){
    // No mode, device or payload accepted on the command line; only the three private inherited handles.
    try{
        const auto handles=child_handles(argc,argv);const auto request=read_request(handles.input);
        if(WaitForSingleObject(handles.stop,0)!=WAIT_TIMEOUT)return 2;
        std::stop_source stop;std::jthread watch([&](std::stop_token own){while(!own.stop_requested()){const auto rc=WaitForSingleObject(handles.stop,40);if(rc!=WAIT_TIMEOUT){stop.request_stop();return;}}});
        std::uint32_t sequence=0;auto publish=[&](Kind kind,Bytes payload){if(stop.stop_requested()||WaitForSingleObject(handles.stop,0)!=WAIT_TIMEOUT)throw std::runtime_error("QR cancelled");if(!send(handles.output,kind,++sequence,request.nonce,payload.v))throw std::runtime_error("QR private pipe closed");};
        Done status=Done::failed;
        try{
            if(request.kind==Kind::list){auto devices=list_qr_cameras(stop.get_token());publish(Kind::devices,devices_payload(devices));status=devices.empty()?Done::empty:Done::ok;}
            else if(request.kind==Kind::scan){
                auto result=scan_qr_camera(request.id,stop.get_token(),[&](const QrCameraFrame& frame){publish(Kind::preview,frame_payload(frame));});
                struct Wipe{QrScanResult& value;~Wipe(){clear_qr_result(value);}} wipe{result};
                if(stop.stop_requested())status=Done::cancelled;else if(result.hits.empty())status=Done::empty;else{publish(Kind::result,result_payload(result));status=Done::ok;}
            }
        }catch(...){status=stop.stop_requested()?Done::cancelled:Done::unavailable;}
        if(stop.stop_requested()||WaitForSingleObject(handles.stop,0)!=WAIT_TIMEOUT)return 2;
        publish(Kind::done,done_payload(status));watch.request_stop();return 0;
    }catch(...){return 2;} // Never print private device names, QR values or frame contents.
}
