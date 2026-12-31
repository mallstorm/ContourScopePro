#include <windows.h>
#include "contour/mqtt_win.hpp"
#include <array>
#include <cstring>
#include <algorithm>
#include <map>
#include <stdexcept>
namespace contour {
namespace {
void wipe(std::string& s){if(!s.empty())SecureZeroMemory(s.data(),s.size());}
struct Secrets{std::string& user;std::string& pass;~Secrets(){wipe(user);wipe(pass);}};
struct PacketSecret{mqtt::Bytes& b;bool active;~PacketSecret(){if(active&&!b.empty())SecureZeroMemory(b.data(),b.size());}};
}
MqttClient::MqttClient(std::string host,unsigned short port,bool tls,std::string client,std::string user,std::string password,std::stop_token stop) try
    :stream_(std::move(host),port,tls,stop){
    Secrets credentials{user,password};send(mqtt::connect(client,user,password),stop,true);
    auto p=packet(stop,std::chrono::seconds(8));if(!p)throw std::runtime_error("MQTT: CONNACK не получен");mqtt::connack(*p);
}catch(...){wipe(user);wipe(password);throw;}
void MqttClient::send(mqtt::Bytes b,std::stop_token stop,bool sensitive){
    PacketSecret secret{b,sensitive};if(closed_)throw std::runtime_error("MQTT: соединение закрыто");stream_.send(b,stop);last_sent_=Clock::now();
}
std::optional<mqtt::Packet> MqttClient::packet(std::stop_token stop,std::chrono::milliseconds timeout){
    auto deadline=Clock::now()+timeout;std::array<std::uint8_t,8192> b{};
    do{if(auto p=reader_.next())return p;auto t=std::max(std::chrono::milliseconds(0),std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()));auto n=stream_.receive(b,stop,t);if(!n)return std::nullopt;reader_.feed(std::span(b.data(),n));}while(Clock::now()<deadline);
    return reader_.next();
}
std::uint16_t MqttClient::id(){if(subs_.size()+unsubs_.size()>=32)throw std::runtime_error("MQTT: слишком много неподтверждённых запросов");do{if(++next_id_==0)++next_id_;}while(subs_.contains(next_id_)||unsubs_.contains(next_id_));return next_id_;}
std::uint16_t MqttClient::subscribe(std::string_view f,std::stop_token stop){auto n=id();send(mqtt::subscribe(n,f),stop);subs_.emplace(n,Clock::now());return n;}
std::uint16_t MqttClient::unsubscribe(std::string_view f,std::stop_token stop){auto n=id();send(mqtt::unsubscribe(n,f),stop);unsubs_.emplace(n,Clock::now());return n;}
void MqttClient::publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain,std::stop_token stop){send(mqtt::publish(topic,payload,retain),stop,true);}
std::optional<MqttEvent> MqttClient::poll(std::stop_token stop,std::chrono::milliseconds timeout){
    if(closed_)throw std::runtime_error("MQTT: соединение закрыто");
    auto now=Clock::now();for(const auto& pending:{&subs_,&unsubs_})for(const auto& [id,since]:*pending)if(now-since>=std::chrono::seconds(10))throw std::runtime_error("MQTT: брокер не подтвердил подписку/отписку (id " + std::to_string(id) + ")");
    if(ping_wait_&&now-ping_sent_>=std::chrono::seconds(10))throw std::runtime_error("MQTT: брокер не ответил на PING");
    if(!ping_wait_&&now-last_sent_>=std::chrono::seconds(20)){send(mqtt::ping(),stop);ping_wait_=true;ping_sent_=Clock::now();}
    auto p=packet(stop,std::min(timeout,std::chrono::milliseconds(250)));if(!p)return std::nullopt;
    if((p->header>>4)==3)return MqttEvent{MqttEvent::Kind::message,mqtt::message(*p),0};
    if(p->header==0x90){auto n=mqtt::suback(*p);if(!subs_.erase(n))throw std::runtime_error("MQTT: неизвестный SUBACK");return MqttEvent{MqttEvent::Kind::subscribed,{},n};}
    if(p->header==0xb0){auto n=mqtt::unsuback(*p);if(!unsubs_.erase(n))throw std::runtime_error("MQTT: неизвестный UNSUBACK");return MqttEvent{MqttEvent::Kind::unsubscribed,{},n};}
    if(mqtt::pingresp(*p)&&ping_wait_){ping_wait_=false;return MqttEvent{MqttEvent::Kind::ping,{},0};}
    throw std::runtime_error("MQTT: неожиданный пакет брокера");
}
void MqttClient::close(std::stop_token stop){if(!closed_){send(mqtt::disconnect(),stop);closed_=true;}}
namespace {
std::shared_ptr<RawStreamScopeLease> exact_mqtt_scope(const std::shared_ptr<RawStreamScopeLease>& lease,const std::string& host,unsigned short port,ScopedMqttTransport mode,bool required_tls,std::string_view client,ScopedMqttAuth auth,bool provider){
    if(!lease||!lease->matches_endpoint(host,port)||!scoped_mqtt_transport_allowed(mode,required_tls)||!mqtt::scoped_client_id(client)||(auth!=ScopedMqttAuth::none&&auth!=ScopedMqttAuth::credentials)||provider!=(auth==ScopedMqttAuth::credentials))
        throw std::invalid_argument("MQTT: точный локальный контекст или параметры входа не подтверждены");
    return lease;
}
struct ScopedRxWipe{std::array<std::uint8_t,8192>& b;~ScopedRxWipe(){SecureZeroMemory(b.data(),b.size());}};
struct ScopedMessageWipe{mqtt::Message& m;bool release=false;~ScopedMessageWipe(){if(!release)mqtt::clear(m);}};
constexpr std::uint64_t scoped_mqtt_session_rx=16ull*1024*1024;
}
ScopedMqttClient::ScopedMqttClient(std::string host,unsigned short port,ScopedMqttTransport mode,bool required_tls,std::string_view client,ScopedMqttAuth auth,std::function<ScopedMqttCredentials()> provider,std::shared_ptr<RawStreamScopeLease> lease,std::stop_token stop):
    lease_(std::move(lease)),token_(stop),stream_(exact_mqtt_scope(lease_,host,port,mode,required_tls,client,auth,bool(provider)),mode==ScopedMqttTransport::tls,stop){
    try{
        pending_filter_.reserve(mqtt::scoped_topic_cap);for(auto& filter:filters_)filter.reserve(mqtt::scoped_topic_cap);
        current();
        if(auth==ScopedMqttAuth::credentials){
            auto credentials=provider(); // only after G1 actual bound socket and TLS proof
            current();send(mqtt::scoped_connect(client,true,credentials.user,credentials.password));current();
        }else{send(mqtt::scoped_connect(client,false,{},{}));current();}
        auto p=packet(std::chrono::seconds(8));if(!p)throw std::runtime_error("MQTT: CONNACK отсутствует");
        PacketSecret wipe_packet{p->body,true};current();mqtt::connack(*p);current();
    }catch(...){clear_owned();throw;}
}
ScopedMqttClient::~ScopedMqttClient(){clear_owned();}
void ScopedMqttClient::token(std::stop_token stop)const{if(stop!=token_)throw std::invalid_argument("MQTT: неверный токен сеанса");}
void ScopedMqttClient::clear_owned()noexcept{
    closed_=true;lease_->revoke();reader_.clear();mqtt::clear(pending_filter_);
    for(auto& f:filters_)mqtt::clear(f);pending_=Pending::none;pending_id_=0;ping_wait_=false;
}
bool ScopedMqttClient::scoped_current(std::stop_token stop)noexcept{
    if(stop!=token_)return false; // foreign caller cannot revoke the active owner
    if(!closed_&&!token_.stop_requested()&&stream_.scoped_current())return true;
    clear_owned();return false;
}
void ScopedMqttClient::current(){if(!scoped_current(token_))throw std::runtime_error("MQTT: разрешение сеанса отозвано");}
void ScopedMqttClient::send(mqtt::Bytes bytes){
    PacketSecret wipe_packet{bytes,true};current();stream_.send(bytes,token_);current();last_sent_=Clock::now();
}
std::optional<mqtt::Packet> ScopedMqttClient::packet(std::chrono::milliseconds timeout){
    auto deadline=Clock::now()+timeout;std::array<std::uint8_t,8192> b{};ScopedRxWipe wipe_rx{b};
    auto next=[&]()->std::optional<mqtt::Packet>{
        current();auto p=reader_.next();
        if(p){PacketSecret wipe_packet{p->body,true};current();wipe_packet.active=false;}
        return p;
    };
    do{
        if(auto p=next())return p;
        current();auto t=std::max(std::chrono::milliseconds(0),std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()));
        auto n=stream_.receive(b,token_,t);current();if(!n)return {};
        received_+=n;if(received_>scoped_mqtt_session_rx)throw std::runtime_error("MQTT: предел данных сеанса");
        reader_.feed(std::span(b.data(),n));SecureZeroMemory(b.data(),n);current();
    }while(Clock::now()<deadline);
    return next();
}
std::uint16_t ScopedMqttClient::allocate_id(){
    if(next_id_==65535)throw std::runtime_error("MQTT: исчерпаны идентификаторы сеанса");
    return static_cast<std::uint16_t>(++next_id_);
}
std::uint16_t ScopedMqttClient::subscribe(std::string_view filter,std::stop_token stop){
    token(stop);current();
    if(filter.size()>mqtt::scoped_topic_cap||!mqtt::valid_topic(filter,true)||pending_!=Pending::none||
       std::find(filters_.begin(),filters_.end(),filter)!=filters_.end()||std::none_of(filters_.begin(),filters_.end(),[](const auto& f){return f.empty();}))
        throw std::invalid_argument("MQTT: неверная, повторная или ожидающая подписка");
    try{
        auto n=allocate_id();pending_filter_.assign(filter);pending_=Pending::subscribe;pending_id_=n;pending_since_=Clock::now();
        current();send(mqtt::scoped_subscribe(n,pending_filter_));current();return n;
    }catch(...){clear_owned();throw;}
}
std::uint16_t ScopedMqttClient::unsubscribe(std::string_view filter,std::stop_token stop){
    token(stop);current();auto at=std::find(filters_.begin(),filters_.end(),filter);
    if(!mqtt::valid_topic(filter,true)||filter.size()>mqtt::scoped_topic_cap||pending_!=Pending::none||at==filters_.end())
        throw std::invalid_argument("MQTT: нет подтверждённой подписки или операция ожидает ответа");
    try{
        auto n=allocate_id();pending_filter_.assign(filter);pending_=Pending::unsubscribe;pending_id_=n;pending_since_=Clock::now();
        // Suppress immediately, even before UNSUBACK. An overlapping still
        // confirmed filter may continue to authorize the same topic.
        mqtt::clear(*at);current();send(mqtt::scoped_unsubscribe(n,pending_filter_));current();return n;
    }catch(...){clear_owned();throw;}
}
void ScopedMqttClient::publish(std::string_view topic,std::span<const std::uint8_t> payload,bool retain,std::stop_token stop){
    token(stop);current();
    if(topic.size()>mqtt::scoped_topic_cap||!mqtt::valid_topic(topic,false)||payload.size()>mqtt::scoped_payload_cap||pending_!=Pending::none)
        throw std::invalid_argument("MQTT: неверная тема/размер или операция ожидает ответа");
    try{current();send(mqtt::scoped_publish(topic,payload,retain));current();}catch(...){clear_owned();throw;}
}
std::optional<MqttEvent> ScopedMqttClient::poll(std::stop_token stop,std::chrono::milliseconds timeout){
    token(stop);
    try{
        current();auto now=Clock::now();
        if(pending_!=Pending::none&&now-pending_since_>=std::chrono::seconds(10))throw std::runtime_error("MQTT: нет подтверждения операции");
        if(ping_wait_&&now-ping_sent_>=std::chrono::seconds(10))throw std::runtime_error("MQTT: нет PINGRESP");
        if(!ping_wait_&&now-last_sent_>=std::chrono::seconds(20)){send(mqtt::ping());ping_wait_=true;ping_sent_=Clock::now();}
        auto p=packet(std::clamp(timeout,std::chrono::milliseconds(0),std::chrono::milliseconds(250)));if(!p)return {};
        PacketSecret wipe_packet{p->body,true};current();
        if((p->header>>4)==3){
            auto m=mqtt::scoped_message(*p);ScopedMessageWipe wipe_message{m};current();
            if(std::none_of(filters_.begin(),filters_.end(),[&](const auto& f){return !f.empty()&&mqtt::filter_matches(f,m.topic);})){current();return {};}
            MqttEvent result{MqttEvent::Kind::message,std::move(m),0};ScopedMessageWipe wipe_result{*result.message};
            current();wipe_result.release=true;return result;
        }
        if(p->header==0x90||p->header==0xb0){
            const auto subscribe=p->header==0x90;
            const auto id=subscribe?mqtt::suback(*p):mqtt::unsuback(*p);
            if(id!=pending_id_||pending_!=(subscribe?Pending::subscribe:Pending::unsubscribe)||Clock::now()-pending_since_>=std::chrono::seconds(10))throw std::runtime_error("MQTT: неизвестное подтверждение");
            current();
            if(subscribe){
                auto at=std::find_if(filters_.begin(),filters_.end(),[](const auto& f){return f.empty();});
                if(at==filters_.end())throw std::runtime_error("MQTT: предел подписок");at->assign(pending_filter_);
            }
            mqtt::clear(pending_filter_);pending_=Pending::none;pending_id_=0;current();
            return MqttEvent{subscribe?MqttEvent::Kind::subscribed:MqttEvent::Kind::unsubscribed,{},id};
        }
        if(mqtt::pingresp(*p)&&ping_wait_&&Clock::now()-ping_sent_<std::chrono::seconds(10)){ping_wait_=false;current();return MqttEvent{MqttEvent::Kind::ping,{},0};}
        throw std::runtime_error("MQTT: неожиданный пакет брокера");
    }catch(...){clear_owned();throw;}
}
void ScopedMqttClient::close(std::stop_token stop){token(stop);clear_owned();} // never a scoped DISCONNECT
namespace {
std::string display_payload(const mqtt::Bytes& b){
    constexpr std::size_t limit=512;auto n=std::min(b.size(),limit);std::string out(b.begin(),b.begin()+n);
    if(!mqtt::valid_utf8(out)){const char* hex="0123456789abcdef";out="HEX ";for(std::size_t i=0;i<n;++i){out.push_back(hex[b[i]>>4]);out.push_back(hex[b[i]&15]);out.push_back(' ');}}
    if(n<b.size())out+=" … (всего "+std::to_string(b.size())+" байт)";
    return out;
}
}
NativeMqtt::~NativeMqtt(){stop();}
MqttState NativeMqtt::state()const{std::lock_guard guard(mutex_);return state_;}
void NativeMqtt::phase(MqttState::Phase p,std::string note){
    std::function<void()> cb;{std::lock_guard guard(mutex_);state_.phase=p;state_.note=std::move(note);cb=notify_;}closed_.notify_all();if(cb)cb();
}
void NativeMqtt::report(std::string line){
    std::function<void()> cb;{std::lock_guard guard(mutex_);if(state_.lines.size()>=60)state_.lines.erase(state_.lines.begin());state_.lines.push_back(std::move(line));cb=notify_;}if(cb)cb();
}
void NativeMqtt::start(std::string host,unsigned short port,bool tls,std::string client,std::string user,std::string pass,std::function<void()> notify){
    stop();
    {std::lock_guard guard(mutex_);state_={MqttState::Phase::connecting,"Подключение…",{},0};closing_=false;notify_=std::move(notify);}
    worker_=std::jthread([this,h=std::move(host),port,tls,client=std::move(client),user=std::move(user),pass=std::move(pass)](std::stop_token stop)mutable{
        Secrets credentials{user,pass};
        try{
            MqttClient c(h,port,tls,client,std::move(user),std::move(pass),stop);
            phase(MqttState::Phase::connected,tls?"Подключено · TLS":"Подключено · без шифрования");
            std::map<std::uint16_t,std::string> pending;
            while(!stop.stop_requested()){
                Action a{};bool has=false,closing=false;
                {std::lock_guard guard(mutex_);closing=closing_;if(!actions_.empty()&&!closing){a=std::move(actions_.front());actions_.pop_front();has=true;}}
                if(closing){c.close(stop);break;}
                if(has){
                    if(a.kind==Action::Kind::subscribe){auto id=c.subscribe(a.topic,stop);pending[id]=a.topic;report("Подписка отправлена: "+a.topic);}
                    else if(a.kind==Action::Kind::unsubscribe){auto id=c.unsubscribe(a.topic,stop);pending[id]=a.topic;report("Отписка отправлена: "+a.topic);}
                    else{auto bytes=std::span(reinterpret_cast<const std::uint8_t*>(a.payload.data()),a.payload.size());c.publish(a.topic,bytes,a.retain,stop);report("Отправлено QoS0 (без подтверждения доставки): "+a.topic+(a.retain?" · retain":""));wipe(a.payload);}
                }
                if(auto e=c.poll(stop,std::chrono::milliseconds(100))){
                    if(e->kind==MqttEvent::Kind::message&&e->message){
                        {std::lock_guard guard(mutex_);++state_.received;}
                        auto topic=e->message->topic.substr(0,256);while(!mqtt::valid_utf8(topic)&&!topic.empty())topic.pop_back();
                        report(topic+(e->message->retained?" · retain":"")+" | "+display_payload(e->message->payload));
                    }else if(e->kind==MqttEvent::Kind::subscribed||e->kind==MqttEvent::Kind::unsubscribed){
                        auto it=pending.find(e->id);if(it==pending.end())throw std::runtime_error("MQTT: неожиданный id");
                        report(std::string(e->kind==MqttEvent::Kind::subscribed?"Подписка подтверждена: ":"Отписка подтверждена: ")+it->second);pending.erase(it);
                    }
                }
            }
            phase(MqttState::Phase::off,"Отключено");
        }catch(const std::exception& e){phase(stop.stop_requested()?MqttState::Phase::off:MqttState::Phase::failed,stop.stop_requested()?"Отключено":e.what());}
    });
}
bool NativeMqtt::queue(Action a){
    std::lock_guard guard(mutex_);if(state_.phase!=MqttState::Phase::connected||closing_||actions_.size()>=32)return false;actions_.push_back(std::move(a));return true;
}
bool NativeMqtt::subscribe(std::string t){return mqtt::valid_topic(t,true)&&t.size()<=512&&queue({Action::Kind::subscribe,std::move(t),{},false});}
bool NativeMqtt::unsubscribe(std::string t){return mqtt::valid_topic(t,true)&&t.size()<=512&&queue({Action::Kind::unsubscribe,std::move(t),{},false});}
bool NativeMqtt::publish(std::string t,std::string p,bool retain){return mqtt::valid_topic(t,false)&&t.size()<=512&&p.size()<=65536&&queue({Action::Kind::publish,std::move(t),std::move(p),retain});}
void NativeMqtt::stop(){
    // Cancellation must not block the UI longer than the bounded TCP/TLS operation.
    {std::unique_lock guard(mutex_);closing_=true;notify_={};for(auto& a:actions_)wipe(a.payload);actions_.clear();
        if(worker_.joinable()&&state_.phase==MqttState::Phase::connected)
            closed_.wait_for(guard,std::chrono::milliseconds(350),[&]{return state_.phase!=MqttState::Phase::connected;});}
    if(worker_.joinable()){worker_.request_stop();worker_.join();}
    {std::lock_guard guard(mutex_);state_.phase=MqttState::Phase::off;state_.note="Отключено";state_.lines.clear();state_.received=0;}
}
namespace {
struct MqttTextWipe{std::string& value;~MqttTextWipe(){mqtt::clear(value);}};
struct ScopedNativeAction{
    ScopedMqttOperation kind=ScopedMqttOperation::none;std::string topic,payload;bool retain=false;
    void clear()noexcept{mqtt::clear(topic);mqtt::clear(payload);retain=false;kind=ScopedMqttOperation::none;}
    ~ScopedNativeAction(){clear();}
};
struct ScopedNativeLaunch{
    std::string client;std::function<ScopedMqttCredentials()> provider;
    ~ScopedNativeLaunch(){mqtt::clear(client);}
};
struct ScopedNativeEventWipe{MqttEvent& e;~ScopedNativeEventWipe(){if(e.message)mqtt::clear(*e.message);}};
constexpr std::size_t scoped_mqtt_display_max=65536;
}
struct ScopedNativeMqtt::Shared{
    mutable std::mutex mutex;const std::shared_ptr<RawStreamScopeLease> lease;
    ScopedMqttState state;ScopedNativeAction queued;bool revoked=false;
    Shared(std::uint64_t generation,std::shared_ptr<RawStreamScopeLease> scope):lease(std::move(scope)){
        state.generation=generation;state.phase=MqttState::Phase::connecting;state.note="Подключение…";state.cleanup_pending=true;
        state.text.reserve(scoped_mqtt_display_max);queued.topic.reserve(mqtt::scoped_topic_cap);queued.payload.reserve(mqtt::scoped_payload_cap);
    }
    ~Shared(){queued.clear();mqtt::clear(state.text);}
    bool live(std::stop_token stop)const noexcept{return !revoked&&!stop.stop_requested()&&!lease->revoked();}
    void require_live(std::stop_token stop)const{if(!live(stop))throw std::runtime_error("scope revoked");}
    void halt_locked(bool requested)noexcept{
        revoked=true;queued.clear();mqtt::clear(state.text);state.operation_pending=false;state.operation=ScopedMqttOperation::none;state.result=ScopedMqttOperationResult::idle;state.pending_id=state.last_ack_id=0;state.confirmed_filters=state.received=0;
        state.phase=requested?MqttState::Phase::off:MqttState::Phase::failed;
        try{state.note=requested?"Отключено · завершение сеанса":"Локальный MQTT-сеанс завершён или не подтверждён";}catch(...){state.note.clear();}
    }
    void halt(bool requested){std::lock_guard lock(mutex);if(!revoked)halt_locked(requested);}
    void ready(std::stop_token stop,ScopedMqttTransport mode){
        std::lock_guard lock(mutex);require_live(stop);state.phase=MqttState::Phase::connected;state.note=mode==ScopedMqttTransport::tls?"Подключено · TLS":"Подключено · без шифрования";
    }
    bool take(std::stop_token stop,ScopedNativeAction& action){
        std::lock_guard lock(mutex);require_live(stop);if(!state.operation_pending||state.result!=ScopedMqttOperationResult::queued)return false;
        action.kind=queued.kind;action.topic.assign(queued.topic);action.payload.assign(queued.payload);action.retain=queued.retain;queued.clear();
        // Keep the slot occupied through actual send and, for subscriptions,
        // through matching actual SUBACK/UNSUBACK.
        return true;
    }
    void transmitted(std::stop_token stop,ScopedMqttOperation kind,std::uint16_t id){
        std::lock_guard lock(mutex);require_live(stop);
        if(!state.operation_pending||state.operation!=kind||state.result!=ScopedMqttOperationResult::queued)throw std::runtime_error("invalid operation");
        if(kind==ScopedMqttOperation::publish){if(id)throw std::runtime_error("unexpected packet id");state.operation_pending=false;state.result=ScopedMqttOperationResult::sent_qos0;}
        else{if(!id)throw std::runtime_error("missing packet id");state.pending_id=id;state.result=ScopedMqttOperationResult::waiting_ack;}
    }
    void local_reject(std::stop_token stop,ScopedMqttOperation kind){
        std::lock_guard lock(mutex);require_live(stop);
        if(!state.operation_pending||state.operation!=kind||state.result!=ScopedMqttOperationResult::queued)throw std::runtime_error("invalid operation");
        state.operation_pending=false;state.pending_id=0;state.result=ScopedMqttOperationResult::rejected;
    }
    void acknowledge(std::stop_token stop,const MqttEvent& event){
        std::lock_guard lock(mutex);require_live(stop);
        if(!state.operation_pending||!scoped_mqtt_ack_matches(state.operation,state.result,state.pending_id,event.kind,event.id))throw std::runtime_error("unexpected ACK");
        if(event.kind==MqttEvent::Kind::subscribed){if(state.confirmed_filters>=16)throw std::runtime_error("filter cap");++state.confirmed_filters;}
        else{if(!state.confirmed_filters)throw std::runtime_error("filter count");--state.confirmed_filters;}
        state.pending_id=0;state.last_ack_id=event.id;state.operation_pending=false;state.result=ScopedMqttOperationResult::confirmed;
    }
    void append(std::stop_token stop,const std::string& preview){
        std::lock_guard lock(mutex);require_live(stop);
        if(preview.size()>scoped_mqtt_display_max)throw std::runtime_error("preview cap");
        if(state.text.size()+preview.size()>scoped_mqtt_display_max){
            auto drop=state.text.size()+preview.size()-scoped_mqtt_display_max;
            while(drop<state.text.size()&&(static_cast<unsigned char>(state.text[drop])&0xc0)==0x80)++drop;
            const auto remain=state.text.size()-drop;std::memmove(state.text.data(),state.text.data()+drop,remain);
            SecureZeroMemory(state.text.data()+remain,drop);state.text.resize(remain);
        }
        state.text.append(preview);++state.received;
        if(!live(stop)){halt_locked(stop.stop_requested());throw std::runtime_error("scope revoked");}
    }
};
ScopedNativeMqtt::~ScopedNativeMqtt(){stop();}
ScopedMqttState ScopedNativeMqtt::state()const{
    if(!shared_)return {};
    std::lock_guard lock(shared_->mutex);
    if(shared_->lease->revoked()&&!shared_->revoked)shared_->halt_locked(false);
    auto result=shared_->state;
    if(shared_->lease->revoked()&&!shared_->revoked){shared_->halt_locked(false);mqtt::clear(result.text);result=shared_->state;}
    return result;
}
bool ScopedNativeMqtt::poll_cleanup(){
    if(worker_.joinable()){if(WaitForSingleObject(worker_.native_handle(),0)!=WAIT_OBJECT_0)return false;worker_.join();}
    if(shared_){std::lock_guard lock(shared_->mutex);shared_->state.cleanup_pending=false;}return true;
}
std::uint64_t ScopedNativeMqtt::start(std::string host,unsigned short port,ScopedMqttTransport mode,bool required_tls,std::string client,ScopedMqttAuth auth,std::function<ScopedMqttCredentials()> provider,std::shared_ptr<RawStreamScopeLease> lease){
    MqttTextWipe wipe_client{client};
    if(!lease||lease->revoked()||!lease->matches_endpoint(host,port)||!scoped_mqtt_transport_allowed(mode,required_tls)||!mqtt::scoped_client_id(client)||(auth!=ScopedMqttAuth::none&&auth!=ScopedMqttAuth::credentials)||bool(provider)!=(auth==ScopedMqttAuth::credentials))throw std::invalid_argument("MQTT: точный локальный контекст или вход не подтверждён");
    if(!poll_cleanup())throw std::runtime_error("MQTT: предыдущий сеанс ещё не завершён");
    if(next_generation_==UINT64_MAX)throw std::runtime_error("MQTT: исчерпан номер сеанса");
    auto shared=std::make_shared<Shared>(++next_generation_,std::move(lease));shared_=shared;
    try{
        auto launch=std::make_shared<ScopedNativeLaunch>();launch->client=client;launch->provider=std::move(provider);
        worker_=std::jthread([shared,host=std::move(host),port,mode,required_tls,auth,launch=std::move(launch)](std::stop_token stop)mutable{
            try{
                // Claim even when pre-stopped; I1/G1 owns the credential gate
                // and rejects duplicate leases without affecting other owners.
                ScopedMqttClient client(host,port,mode,required_tls,launch->client,auth,std::move(launch->provider),shared->lease,stop);
                launch.reset();
                auto current=[&]{if(!client.scoped_current(stop))throw std::runtime_error("scope revoked");std::lock_guard lock(shared->mutex);shared->require_live(stop);};
                current();shared->ready(stop,mode);current();
                for(;;){
                    current();ScopedNativeAction a;
                    if(shared->take(stop,a)){
                        current();std::uint16_t id=0;bool rejected=false;
                        try{
                            if(a.kind==ScopedMqttOperation::subscribe)id=client.subscribe(a.topic,stop);
                            else if(a.kind==ScopedMqttOperation::unsubscribe)id=client.unsubscribe(a.topic,stop);
                            else if(a.kind==ScopedMqttOperation::publish)client.publish(a.topic,std::span(reinterpret_cast<const std::uint8_t*>(a.payload.data()),a.payload.size()),a.retain,stop);
                            else throw std::runtime_error("invalid operation");
                        }catch(const std::invalid_argument&){current();shared->local_reject(stop,a.kind);rejected=true;}
                        current();if(!rejected)shared->transmitted(stop,a.kind,id);a.clear();
                    }
                    current();auto e=client.poll(stop,std::chrono::milliseconds(100));
                    if(e){
                        ScopedNativeEventWipe wipe_event{*e};current();
                        if(e->kind==MqttEvent::Kind::message&&e->message){
                            const auto& m=*e->message;
                            auto topic=mqtt::scoped_preview(m.topic);MqttTextWipe wipe_topic{topic};
                            auto payload=mqtt::scoped_preview(m.payload.empty()?std::string_view{}:std::string_view(reinterpret_cast<const char*>(m.payload.data()),m.payload.size()));MqttTextWipe wipe_payload{payload};
                            std::string preview;preview.reserve(topic.size()+payload.size()+32);MqttTextWipe wipe_preview{preview};
                            preview+=topic;if(m.retained)preview+=" · retain";preview+=" | ";preview+=payload;preview+='\n';
                            current();shared->append(stop,preview);current();
                        }else if(e->kind==MqttEvent::Kind::subscribed||e->kind==MqttEvent::Kind::unsubscribed){current();shared->acknowledge(stop,*e);current();}
                    }
                    current();
                }
            }catch(...){launch.reset();shared->halt(stop.stop_requested());}
        });
    }catch(...){shared->halt(true);{std::lock_guard lock(shared->mutex);shared->state.cleanup_pending=false;}throw;}
    return shared->state.generation;
}
std::optional<std::uint64_t> ScopedNativeMqtt::submit(std::uint64_t generation,ScopedMqttOperation kind,std::string topic,std::string payload,bool retain){
    MqttTextWipe t{topic},p{payload};if(!shared_)return {};
    const bool filter=kind==ScopedMqttOperation::subscribe||kind==ScopedMqttOperation::unsubscribe;
    if((!filter&&kind!=ScopedMqttOperation::publish)||topic.size()>mqtt::scoped_topic_cap||!mqtt::valid_topic(topic,filter)||payload.size()>mqtt::scoped_payload_cap||(filter&&(!payload.empty()||retain)))return {};
    std::lock_guard lock(shared_->mutex);
    if(!scoped_mqtt_slot_allowed(shared_->state.generation==generation,shared_->revoked,shared_->lease->revoked(),shared_->state.phase==MqttState::Phase::connected,shared_->state.operation_pending)||shared_->state.operation_serial==UINT64_MAX)return {};
    try{shared_->queued.topic.assign(topic);shared_->queued.payload.assign(payload);shared_->queued.kind=kind;shared_->queued.retain=retain;}
    catch(...){shared_->queued.clear();throw;}
    shared_->state.operation=kind;shared_->state.result=ScopedMqttOperationResult::queued;shared_->state.operation_pending=true;shared_->state.pending_id=shared_->state.last_ack_id=0;
    const auto serial=++shared_->state.operation_serial;
    if(shared_->lease->revoked()){shared_->halt_locked(false);return {};}
    return serial;
}
void ScopedNativeMqtt::request_stop(std::uint64_t generation){
    if(!shared_||shared_->state.generation!=generation)return;
    shared_->halt(true);if(worker_.joinable())worker_.request_stop();
}
void ScopedNativeMqtt::stop(){
    if(shared_)request_stop(shared_->state.generation);if(worker_.joinable())worker_.join();
    if(shared_){std::lock_guard lock(shared_->mutex);shared_->state.cleanup_pending=false;}
}

}
