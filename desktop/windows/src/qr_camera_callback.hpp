#pragma once
// Internal COM callback used only by the local QR source reader and owned native tests.
#include <windows.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <stop_token>
#include <utility>
namespace contour::qr_camera_detail {
struct SamplePtr{
    IMFSample* p=nullptr;SamplePtr()=default;explicit SamplePtr(IMFSample* adopt):p(adopt){}
    SamplePtr(const SamplePtr&)=delete;SamplePtr& operator=(const SamplePtr&)=delete;
    SamplePtr(SamplePtr&& other)noexcept:p(std::exchange(other.p,nullptr)){}
    SamplePtr& operator=(SamplePtr&& other)noexcept{if(this!=&other){if(p)p->Release();p=std::exchange(other.p,nullptr);}return *this;}
    ~SamplePtr(){if(p)p->Release();}
};
struct Packet{SamplePtr sample;HRESULT status=S_OK;DWORD flags=0;};
class Callback final:public IMFSourceReaderCallback{
    const std::stop_token ticket;
    std::atomic<ULONG> refs{1};std::mutex mutex;std::condition_variable signal;
    bool live=true,outstanding=false,received=false,flushed=false;Packet packet;
public:
    explicit Callback(std::stop_token stop):ticket(stop){}
    STDMETHODIMP QueryInterface(REFIID iid,void** out)override{
        if(!out)return E_POINTER;*out=nullptr;if(iid==__uuidof(IUnknown)||iid==__uuidof(IMFSourceReaderCallback)){*out=static_cast<IMFSourceReaderCallback*>(this);AddRef();return S_OK;}return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef()override{return ++refs;}
    STDMETHODIMP_(ULONG) Release()override{auto n=--refs;if(!n)delete this;return n;}
    STDMETHODIMP OnReadSample(HRESULT status,DWORD,DWORD flags,LONGLONG,IMFSample* sample)override{
        // No user callback, decoding, UI access or work after this session is disarmed.
        try{std::lock_guard lock(mutex);if(!live||ticket.stop_requested()||!outstanding||received)return S_OK;
            if(sample)sample->AddRef();packet.sample=SamplePtr(sample);packet.status=status;packet.flags=flags;received=true;signal.notify_all();return S_OK;
        }catch(...){return E_FAIL;}
    }
    STDMETHODIMP OnEvent(DWORD,IMFMediaEvent*)override{return S_OK;}
    STDMETHODIMP OnFlush(DWORD)override{try{std::lock_guard lock(mutex);flushed=true;signal.notify_all();return S_OK;}catch(...){return E_FAIL;}}
    void wait_flush()noexcept{try{std::unique_lock lock(mutex);signal.wait_for(lock,std::chrono::milliseconds(500),[&]{return flushed;});}catch(...){}}
    void arm(){std::lock_guard lock(mutex);if(!live||ticket.stop_requested()||outstanding||received)throw std::runtime_error("Локальная камера: повторное чтение");outstanding=true;}
    void disarm()noexcept{
        try{Packet old;{std::lock_guard lock(mutex);live=false;outstanding=false;received=false;old=std::move(packet);signal.notify_all();}}catch(...){}
    }
    Packet wait(std::stop_token stop){
        if(stop!=ticket||ticket.stop_requested())throw std::runtime_error("Распознавание отменено");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);std::unique_lock lock(mutex);
        while(live&&!received&&!ticket.stop_requested()&&!stop.stop_requested()&&std::chrono::steady_clock::now()<deadline)signal.wait_for(lock,std::chrono::milliseconds(40));
        if(stop!=ticket||ticket.stop_requested())throw std::runtime_error("Распознавание отменено");if(!live||!received)throw std::runtime_error("Локальная камера: нет ответа на чтение кадра");
        outstanding=false;received=false;return std::move(packet);
    }
};
}
