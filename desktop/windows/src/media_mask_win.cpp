#include "contour/media_mask.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
namespace contour {
MediaMaskResult scan_media_mask(const MediaMaskPlan& plan,const std::string& route,std::stop_token external){
    if(plan.candidates.empty()||plan.candidates.size()>32)throw std::invalid_argument("1–32 проверяемых URL");
    std::set<std::string> seen;for(const auto& uri:plan.candidates){
        auto checked=Url::parse(uri.string());if(uri.origin()!=plan.origin||checked.origin()!=plan.origin||checked.string()!=uri.string()||!seen.insert(uri.string()).second)throw std::invalid_argument("Проверяется один фиксированный сервер");
    }
    MediaMaskResult result;result.requested=static_cast<unsigned>(plan.candidates.size());
    if(external.stop_requested()){result.cancelled=true;return result;}
    std::stop_source shared;std::stop_callback callback(external,[&]{shared.request_stop();});
    std::atomic<size_t> next{0};std::atomic_bool limited{false};std::mutex mutex,clock_mutex;std::condition_variable_any wake;
    std::jthread deadline([&](std::stop_token stopped){
        std::unique_lock lock(clock_mutex);wake.wait_for(lock,stopped,std::chrono::seconds(90),[]{return false;});
        if(!stopped.stop_requested()){limited=true;shared.request_stop();}
    });
    {
        std::vector<std::jthread> workers;
        for(size_t worker=0;worker<std::min<size_t>(2,plan.candidates.size());++worker)workers.emplace_back([&]{
            while(!shared.stop_requested()){
                auto index=next.fetch_add(1);if(index>=plan.candidates.size()||shared.stop_requested())break;
                StreamProbe sample;
                try{sample=probe_stream(plan.candidates[index],route,shared.get_token());}catch(...){sample.state=StreamProbeState::unavailable;}
                if(sample.http_code==429||sample.http_code==503){limited=true;shared.request_stop();}
                if(sample.state==StreamProbeState::cancelled)continue;
                std::lock_guard lock(mutex);++result.checked;
                if(sample.state==StreamProbeState::sample&&sample.bytes>0)result.hits.push_back({plan.candidates[index],std::move(sample)});
                else if(sample.state==StreamProbeState::manifest)++result.manifest_only;
                else ++result.unavailable;
            }
        });
    } // jthread joins; the worker deliberately uses shared stop, not destructor stop.
    deadline.request_stop();wake.notify_all();if(deadline.joinable())deadline.join();
    result.cancelled=external.stop_requested();result.limited=limited.load();
    return result;
}
}
