// Dedicated selected MQTT view. All App/HWND operations are UI-thread-only.
bool guided_mqtt_view(){return root==1&&state().page=="mqtt-live";}
bool guided_mqtt_current(const std::shared_ptr<GuidedMqtt>& ctx){
    if(!ctx||ctx!=guided_mqtt||!guided_mqtt_view()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||!ctx->ticket.valid(GetTickCount64())||!network_ui_fresh()||(route_busy()&&route_phase!=RouteHostPhase::ready)||(ctx->lease&&ctx->lease->revoked()))return false;
    if(!mqtt_live_native_current(ctx->ticket.authenticated(),bool(ctx->client),bool(ctx->lease),ctx->lease&&ctx->lease->revoked(),ctx->native_generation!=0))return false;
    auto owner=ctx->owner;if(ctx->ticket.authenticated())owner.expires_ms=(std::numeric_limits<std::uint64_t>::max)();
    return guided_scope_matches(owner,network_scope_ui)&&ctx->ticket.valid(GetTickCount64());
}
bool guided_mqtt_cleanup_ready(){
    if(!guided_mqtt_cleanup.joinable())return true;
    if(WaitForSingleObject(guided_mqtt_cleanup.native_handle(),0)!=WAIT_OBJECT_0)return false;
    guided_mqtt_cleanup.join();return true;
}
void reap_guided_mqtt(const std::shared_ptr<GuidedMqtt>& ctx){
    if(!ctx||!ctx->client||!guided_mqtt_cleanup_ready())return;
    try{guided_mqtt_cleanup=std::jthread([client=ctx->client]()mutable{client->stop();client.reset();});ctx->client.reset();}
    catch(...){/* keep exact client and retry off UI */}
}
static constexpr wchar_t guided_mqtt_property[]=L"ContourScopedMqttOwner";
static constexpr int mqtt_live_id=26212,mqtt_live_user=26213,mqtt_live_password=26214,mqtt_live_filter=26215,mqtt_live_topic=26216,mqtt_live_payload=26217,mqtt_live_output=26218;
static LRESULT CALLBACK guided_mqtt_edit_proc(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(message==WM_NCDESTROY){RemoveWindowSubclass(window,guided_mqtt_edit_proc,76);return DefSubclassProc(window,message,wp,lp);}
    if(message==WM_COPY||message==WM_CUT||message==WM_PASTE||message==WM_CONTEXTMENU||message==WM_UNDO||message==EM_UNDO)return 0;
    if(message==WM_KEYDOWN&&((GetKeyState(VK_CONTROL)<0&&(wp=='C'||wp=='V'||wp=='X'||wp=='Z'||wp==VK_INSERT))||(GetKeyState(VK_SHIFT)<0&&(wp==VK_INSERT||wp==VK_DELETE))))return 0;
    if(message==WM_CHAR&&(wp==3||wp==22||wp==24||wp==26))return 0;
    return DefSubclassProc(window,message,wp,lp);
}
bool guided_mqtt_control(HWND c,int id,const std::shared_ptr<GuidedMqtt>& owner){
    const bool live=c&&IsWindow(c);return live&&mqtt_live_control_matches(bool(owner),live,GetParent(c)==viewport,GetDlgCtrlID(c)==id,GetPropW(c,guided_mqtt_property)==reinterpret_cast<HANDLE>(owner.get()));
}
HWND guided_mqtt_field(int id,const std::shared_ptr<GuidedMqtt>& ctx){auto it=guided_mqtt_fields.find(id);return it!=guided_mqtt_fields.end()&&guided_mqtt_controls_owner==ctx&&guided_mqtt_control(it->second,id,ctx)?it->second:nullptr;}
void clear_guided_mqtt_controls(const std::shared_ptr<GuidedMqtt>& expected={}){
    auto owner=guided_mqtt_controls_owner;if(expected&&owner!=expected)return;auto fields=std::move(guided_mqtt_fields);guided_mqtt_fields.clear();guided_mqtt_controls_owner.reset();++guided_mqtt_control_serial;
    for(auto [id,c]:fields)if(guided_mqtt_control(c,id,owner)){SetWindowTextW(c,L"");SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);RemovePropW(c,guided_mqtt_property);ShowWindow(c,SW_HIDE);std::erase(widgets,c);DestroyWindow(c);}
}
bool tag_guided_mqtt_control(HWND c,int id,const std::shared_ptr<GuidedMqtt>& ctx){
    if(!guided_mqtt_current(ctx)||!IsWindow(c)||GetParent(c)!=viewport||GetDlgCtrlID(c)!=id||(guided_mqtt_controls_owner&&guided_mqtt_controls_owner!=ctx)||guided_mqtt_fields.contains(id))return false;
    if(!SetPropW(c,guided_mqtt_property,reinterpret_cast<HANDLE>(ctx.get())))return false;
    if(!SetWindowSubclass(c,guided_mqtt_edit_proc,76,0)){RemovePropW(c,guided_mqtt_property);return false;}
    guided_mqtt_controls_owner=ctx;guided_mqtt_fields.emplace(id,c);return true;
}
void revoke_guided_mqtt(){
    auto ctx=guided_mqtt;if(!ctx)return;const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    if(ctx->lease)ctx->lease->revoke();if(ctx->client)ctx->client->request_stop(ctx->native_generation);clear_guided_mqtt_controls(ctx);
    if(fresh&&((rendered_root==1&&rendered_page=="mqtt-live")||(rebuilding&&guided_mqtt_view()))){
        for(int id:{26204,26205,26206,26207,26208,26219,26220,26221,26222})if(auto c=GetDlgItem(viewport,id)){actions.erase(id);EnableWindow(c,FALSE);}
        if(auto c=GetDlgItem(viewport,26223))SetWindowTextW(c,L"Сеанс завершён");
        if(guided_mqtt_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }reap_guided_mqtt(ctx);if(ctx->client||!guided_mqtt_cleanup_ready())SetTimer(hwnd,live_mqtt_timer,150,nullptr);
}
void guard_guided_mqtt(){auto ctx=guided_mqtt;if(!ctx||guided_mqtt_current(ctx))return;revoke_guided_mqtt();if(!guided_mqtt_view()&&!ctx->client&&guided_mqtt_cleanup_ready())guided_mqtt.reset();}
bool guided_mqtt_can_enter_manual(){auto ctx=guided_mqtt;if(ctx){revoke_guided_mqtt();if(ctx->client)return false;}return guided_mqtt_cleanup_ready();}
bool guided_mqtt_manual_idle(){if(!mqtt)return true;auto s=mqtt->state();for(auto& line:s.lines)wipe_live_ssh_text(line);return s.phase!=MqttState::Phase::connected&&s.phase!=MqttState::Phase::connecting;}
void open_lan_mqtt(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||!snapshot||!lan_mqtt_draft_allowed(declaration,host,declaration.port,true)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    if(!guided_mqtt_manual_idle()||!guided_mqtt_can_enter_manual()){MessageBoxW(hwnd,L"Дождитесь завершения предыдущего сеанса MQTT.",L"MQTT",MB_OK);return;}
    owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_mqtt=std::make_shared<GuidedMqtt>(*owner,declaration.port,declaration.protocol=="MQTT TLS");push("mqtt-live");
}
bool guided_mqtt_draft(const std::shared_ptr<GuidedMqtt>& ctx){return guided_mqtt_current(ctx)&&ctx->ticket.can_probe(GetTickCount64())&&!ctx->consent_pending;}
bool clear_guided_mqtt_edit(int id,const std::shared_ptr<GuidedMqtt>& ctx){auto c=guided_mqtt_field(id,ctx);if(!c)return false;const bool ok=SetWindowTextW(c,L"")!=FALSE;SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);if(!ok)revoke_guided_mqtt();return ok;}
bool take_guided_mqtt_edit(int id,const std::shared_ptr<GuidedMqtt>& ctx,GuidedSshText& result,int limit){
    auto c=guided_mqtt_field(id,ctx);if(!c)return false;GuidedSshWide input;int n=GetWindowTextLengthW(c);if(n<0||n>limit){clear_guided_mqtt_edit(id,ctx);return false;}input.value.resize(static_cast<std::size_t>(n)+1,0);bool ok=GetWindowTextW(c,input.value.data(),n+1)==n;ok=clear_guided_mqtt_edit(id,ctx)&&ok;if(!ok)return false;input.value.resize(n);result.value=utf8(input.value);return true;
}
void select_guided_mqtt_mode(const std::shared_ptr<GuidedMqtt>& ctx,ScopedMqttTransport mode){if(!guided_mqtt_draft(ctx)||!scoped_mqtt_transport_allowed(mode,ctx->required_tls))return;ctx->mode=mode;build();}
void select_guided_mqtt_auth(const std::shared_ptr<GuidedMqtt>& ctx,ScopedMqttAuth mode){if(!guided_mqtt_draft(ctx))return;ctx->auth=mode;build();}
void start_guided_mqtt(const std::shared_ptr<GuidedMqtt>& ctx){
    if(!guided_mqtt_draft(ctx)||!scoped_mqtt_transport_allowed(ctx->mode,ctx->required_tls)||ctx->auth==ScopedMqttAuth::unspecified||!wifi_idle()||!guided_mqtt_cleanup_ready()||!guided_mqtt_manual_idle())return;
    const auto mode=ctx->mode;const auto auth=ctx->auth;const auto serial=guided_mqtt_control_serial;ctx->consent_pending=true;
    struct Guard{App* app;std::shared_ptr<GuidedMqtt> ctx;~Guard(){ctx->consent_pending=false;for(int id:{mqtt_live_id,mqtt_live_user,mqtt_live_password})if(app->guided_mqtt_field(id,ctx))app->clear_guided_mqtt_edit(id,ctx);if(ctx==app->guided_mqtt&&!ctx->client&&app->guided_mqtt_view())PostMessageW(app->hwnd,lan_service_refresh_message,0,0);}} guard{this,ctx};
    GuidedSshText client(""),user(""),password("");if(!take_guided_mqtt_edit(mqtt_live_id,ctx,client,128))return;
    if(auth==ScopedMqttAuth::credentials&&(!take_guided_mqtt_edit(mqtt_live_user,ctx,user,1024)||!take_guided_mqtt_edit(mqtt_live_password,ctx,password,4096)))return;
    if(!contour::mqtt::scoped_client_id(client.value)||(auth==ScopedMqttAuth::credentials&&(user.value.empty()||user.value.size()>1024||!contour::mqtt::valid_utf8(user.value)||password.value.size()>4096)))throw std::runtime_error("Укажите допустимый ID и выбранные параметры входа");
    auto warning=mode==ScopedMqttTransport::tls?"TLS проверяет доверенный сертификат и точный IP. Без перехода на открытый режим.":"Без TLS: нет шифрования или подтверждения личности. Пароль и данные видны в сети.";
    if(MessageBoxW(hwnd,wide("Подключиться к "+ctx->owner.target+":"+std::to_string(ctx->port)+" с введённым ID клиента? "+warning+" Чистый сеанс; совпадающий ID может отключить другого клиента. Вход только выбранным способом. Без автоподписок и публикаций.").c_str(),L"MQTT · явное подключение",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
    const auto blank=[&](int id){auto c=guided_mqtt_field(id,ctx);return c&&GetWindowTextLengthW(c)==0;};
    if(!guided_mqtt_current(ctx)||!ctx->ticket.can_probe(GetTickCount64())||ctx->mode!=mode||ctx->auth!=auth||serial!=guided_mqtt_control_serial||!blank(mqtt_live_id)||(auth==ScopedMqttAuth::credentials&&(!blank(mqtt_live_user)||!blank(mqtt_live_password)))||!wifi_idle()||!guided_mqtt_cleanup_ready()||!guided_mqtt_manual_idle())return;
    if(!ctx->ticket.begin_auth(GetTickCount64()))return;const std::weak_ptr<GuidedMqtt> weak=ctx;
    try{
        std::function<ScopedMqttCredentials()> provider;if(auth==ScopedMqttAuth::credentials){auto cred=std::make_shared<ScopedMqttCredentials>();cred->user=std::move(user.value);cred->password=std::move(password.value);provider=[cred]{ScopedMqttCredentials c;c.user=std::move(cred->user);c.password=std::move(cred->password);return c;};}
        ctx->lease=RawStreamScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak]{auto owner=weak.lock();return owner&&owner->ticket.valid(GetTickCount64());});
        ctx->client=std::make_shared<ScopedNativeMqtt>();ctx->native_generation=ctx->client->start(ctx->owner.target,ctx->port,mode,ctx->required_tls,std::move(client.value),auth,std::move(provider),ctx->lease);
        if(!ctx->native_generation||!SetTimer(hwnd,live_mqtt_timer,150,nullptr))throw std::runtime_error("Локальный таймер недоступен");build();
    }catch(...){revoke_guided_mqtt();throw;}
}
struct GuidedMqttStateCopy{ScopedMqttState value;~GuidedMqttStateCopy(){wipe_live_ssh_text(value.text);}};
bool guided_mqtt_connected(const std::shared_ptr<GuidedMqtt>& ctx,const ScopedMqttState& s){return guided_mqtt_current(ctx)&&ctx->ticket.authenticated()&&ctx->client&&ctx->lease&&!ctx->lease->revoked()&&s.generation==ctx->native_generation&&mqtt_live_serial_matches(ctx->submitted_serial,s.operation_serial)&&s.phase==MqttState::Phase::connected;}
void send_guided_mqtt(const std::shared_ptr<GuidedMqtt>& ctx,ScopedMqttOperation op,bool retain){
    if(!guided_mqtt_current(ctx)||!ctx->client||ctx->consent_pending)return;auto client=ctx->client;auto lease=ctx->lease;auto generation=ctx->native_generation;const auto serial=guided_mqtt_control_serial;
    {GuidedMqttStateCopy s{client->state()};if(!guided_mqtt_connected(ctx,s.value)||s.value.operation_pending)return;}
    ctx->consent_pending=true;struct Guard{App* app;std::shared_ptr<GuidedMqtt> ctx;~Guard(){for(int id:{mqtt_live_filter,mqtt_live_topic,mqtt_live_payload})if(app->guided_mqtt_field(id,ctx))app->clear_guided_mqtt_edit(id,ctx);ctx->consent_pending=false;}} guard{this,ctx};
    GuidedSshText topic(""),payload("");const bool publish=op==ScopedMqttOperation::publish;const int topic_id=publish?mqtt_live_topic:mqtt_live_filter;
    if(!take_guided_mqtt_edit(topic_id,ctx,topic,512)||(publish&&!take_guided_mqtt_edit(mqtt_live_payload,ctx,payload,32768)))return;
    {auto wire=publish?contour::mqtt::scoped_publish(topic.value,std::span(reinterpret_cast<const std::uint8_t*>(payload.value.data()),payload.value.size()),retain):op==ScopedMqttOperation::subscribe?contour::mqtt::scoped_subscribe(1,topic.value):contour::mqtt::scoped_unsubscribe(1,topic.value);contour::mqtt::clear(wire);}
    std::string warning=op==ScopedMqttOperation::subscribe?"Подписаться на введённый фильтр? Ответ подтверждает только SUBACK.":op==ScopedMqttOperation::unsubscribe?"Отписаться от введённого фильтра? Ответ подтверждает только UNSUBACK.":retain?(payload.value.empty()?"Отправить пустое retained сообщение? Это может удалить ранее сохранённое сообщение на брокере.":"Опубликовать QoS 0 с Retain? Брокер может сохранить сообщение, оно может управлять устройствами."):"Опубликовать QoS 0 без Retain? Сообщение может управлять устройствами.";
    if(publish)warning+=" Доставка не подтверждается.";warning+=" Брокер: "+ctx->owner.target+":"+std::to_string(ctx->port);
    if(MessageBoxW(hwnd,wide(warning).c_str(),L"MQTT · явное действие",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES||!guided_mqtt_current(ctx)||ctx->client!=client||ctx->lease!=lease||ctx->native_generation!=generation)return;
    GuidedMqttStateCopy now{client->state()};const auto blank=[&](int id){auto c=guided_mqtt_field(id,ctx);return c&&GetWindowTextLengthW(c)==0;};
    if(!mqtt_live_send_allowed(guided_mqtt_connected(ctx,now.value),ctx==guided_mqtt,ctx->ticket.authenticated(),now.value.generation==generation,now.value.phase==MqttState::Phase::connected,now.value.operation_pending,ctx->consent_pending,serial==guided_mqtt_control_serial&&blank(topic_id)&&(!publish||blank(mqtt_live_payload))))return;
    auto submitted=client->submit(generation,op,std::move(topic.value),std::move(payload.value),retain);if(!submitted)throw std::runtime_error("Действие не принято; проверьте состояние сеанса");ctx->submitted_serial=*submitted;
}
bool show_guided_mqtt_output(const std::shared_ptr<GuidedMqtt>& ctx,const ScopedMqttState& state){
    try{
    auto c=guided_mqtt_field(mqtt_live_output,ctx);auto client=ctx->client;auto lease=ctx->lease;
    if(!guided_mqtt_connected(ctx,state)||guided_mqtt_controls_owner!=ctx||!guided_mqtt_control(c,mqtt_live_output,ctx))return false;
    GuidedSshText crlf("");crlf.value.reserve(state.text.size()*2);for(char ch:state.text){if(ch=='\n')crlf.value+='\r';crlf.value+=ch;}
    GuidedSshWide shown;shown.value=wide(crlf.value);
    if(!guided_mqtt_connected(ctx,state)||ctx->client!=client||ctx->lease!=lease||!guided_mqtt_control(c,mqtt_live_output,ctx))return false;
    // Avoid resetting the user's scroll/selection for unchanged native text.
    bool same=false;const auto n=GetWindowTextLengthW(c);
    if(n>=0&&static_cast<std::size_t>(n)==shown.value.size()){
        GuidedSshWide previous;previous.value.resize(static_cast<std::size_t>(n)+1,0);
        same=GetWindowTextW(c,previous.value.data(),n+1)==n&&std::wstring_view(previous.value.data(),n)==shown.value;
    }
    if(!guided_mqtt_connected(ctx,state)||ctx->client!=client||ctx->lease!=lease||guided_mqtt_controls_owner!=ctx||!guided_mqtt_control(c,mqtt_live_output,ctx))return false;
    if(!same){if(!SetWindowTextW(c,shown.value.c_str()))return false;SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);SendMessageW(c,EM_SETSEL,-1,-1);SendMessageW(c,EM_SCROLLCARET,0,0);}
    GuidedMqttStateCopy after{client->state()};
    return guided_mqtt_connected(ctx,after.value)&&ctx->client==client&&ctx->lease==lease&&guided_mqtt_controls_owner==ctx&&guided_mqtt_control(c,mqtt_live_output,ctx);
    }catch(...){return false;}
}
std::string guided_mqtt_status(const ScopedMqttState& state){
    std::string note=state.note;if(state.phase!=MqttState::Phase::connected)return note;
    note+=" · Подписок: "+std::to_string(state.confirmed_filters)+" · Получено: "+std::to_string(state.received);
    switch(state.result){case ScopedMqttOperationResult::queued:note+=" · В очереди";break;case ScopedMqttOperationResult::waiting_ack:note+=" · Ожидается ACK №"+std::to_string(state.pending_id);break;case ScopedMqttOperationResult::confirmed:note+=state.operation==ScopedMqttOperation::subscribe?" · SUBACK №":" · UNSUBACK №";note+=std::to_string(state.last_ack_id);break;case ScopedMqttOperationResult::sent_qos0:note+=" · QoS 0 отправлено, доставка не подтверждена";break;case ScopedMqttOperationResult::rejected:note+=" · Действие отклонено";break;default:break;}return note;
}
void refresh_guided_mqtt(){try{
    guard_guided_mqtt();auto ctx=guided_mqtt;if(!ctx||!guided_mqtt_current(ctx)||!ctx->client){if((!ctx||!ctx->client)&&guided_mqtt_cleanup_ready()){KillTimer(hwnd,live_mqtt_timer);if(root==1&&state().page=="mqtt")if(auto c=GetDlgItem(viewport,26224))EnableWindow(c,TRUE);}return;}
    GuidedMqttStateCopy s{ctx->client->state()};if(!guided_mqtt_current(ctx)||s.value.generation!=ctx->native_generation||s.value.phase==MqttState::Phase::failed||s.value.phase==MqttState::Phase::off){revoke_guided_mqtt();return;}
    if(s.value.phase==MqttState::Phase::connected&&!ctx->ticket.authenticated()){if(!ctx->ticket.finish_auth(GetTickCount64())){revoke_guided_mqtt();return;}build();return;}
    if(ctx->ticket.authenticated()&&!guided_mqtt_connected(ctx,s.value)){revoke_guided_mqtt();return;}if(auto c=GetDlgItem(viewport,26223)){SetWindowTextW(c,wide(guided_mqtt_status(s.value)).c_str());InvalidateRect(c,nullptr,FALSE);}if(!guided_mqtt_current(ctx)){revoke_guided_mqtt();return;}
    if(ctx->ticket.authenticated()){if(!show_guided_mqtt_output(ctx,s.value)){revoke_guided_mqtt();return;}for(int id:{26219,26220,26221,26222})if(auto c=GetDlgItem(viewport,id))EnableWindow(c,!s.value.operation_pending&&!ctx->consent_pending);for(int id:{mqtt_live_filter,mqtt_live_topic,mqtt_live_payload})if(auto c=guided_mqtt_field(id,ctx))EnableWindow(c,!s.value.operation_pending&&!ctx->consent_pending);}
    }catch(...){revoke_guided_mqtt();}}
float guided_mqtt_screen(float w){
    auto ctx=guided_mqtt;float y=8;label("MQTT · выбранное локальное устройство",0,y,w,32,18,true);y+=36;
    if(!guided_mqtt_current(ctx)){label("Локальный контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического входа нет.",0,y,w,66,14,false,false,palette.muted);y+=72;button("Моя сеть",0,y,w,38,[this]{revoke_guided_mqtt();push("tool:devices");},true);return y+46;}
    auto edit=[&](int id,const std::string& text,float x,float yy,float width,float height,DWORD style,int limit){auto c=widget(L"EDIT",text,id,x,yy,width,height,WS_TABSTOP|WS_BORDER|style);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,limit,0);return c;};
    auto private_edit=[&](int id,const wchar_t* cue,float yy,float h,DWORD style,int limit){auto c=edit(id,"",0,yy,w,h,style,limit);if(!(style&ES_MULTILINE))SendMessageW(c,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(cue));if(!tag_guided_mqtt_control(c,id,ctx)){revoke_guided_mqtt();throw std::runtime_error("Локальное поле недоступно");}return c;};
    edit(26202,ctx->owner.target,0,y,w-100,36,ES_READONLY|ES_AUTOHSCROLL,15);edit(26203,std::to_string(ctx->port),w-92,y,92,36,ES_READONLY|ES_AUTOHSCROLL,5);y+=44;
    label(ctx->required_tls?"Объявлен MQTT TLS: только TLS с проверкой доверенного сертификата и IP.":"Выберите транспорт. Без TLS нет шифрования или проверки личности.",0,y,w,58,14,true,false,palette.muted);y+=64;
    const auto half=(w-8)/2;
    if(!ctx->client){button("TLS",0,y,ctx->required_tls?w:half,35,[this,ctx]{select_guided_mqtt_mode(ctx,ScopedMqttTransport::tls);},ctx->mode==ScopedMqttTransport::tls,nullptr,26204);if(!ctx->required_tls)button("Без TLS",half+8,y,half,35,[this,ctx]{select_guided_mqtt_mode(ctx,ScopedMqttTransport::plain);},ctx->mode==ScopedMqttTransport::plain,nullptr,26205);y+=42;
        button("Без входа",0,y,half,35,[this,ctx]{select_guided_mqtt_auth(ctx,ScopedMqttAuth::none);},ctx->auth==ScopedMqttAuth::none,nullptr,26206);button("Логин / пароль",half+8,y,half,35,[this,ctx]{select_guided_mqtt_auth(ctx,ScopedMqttAuth::credentials);},ctx->auth==ScopedMqttAuth::credentials,nullptr,26207);y+=42;
        private_edit(mqtt_live_id,L"Уникальный ID клиента",y,36,ES_AUTOHSCROLL,128);y+=44;if(ctx->auth==ScopedMqttAuth::credentials){private_edit(mqtt_live_user,L"Логин",y,36,ES_AUTOHSCROLL,1024);y+=44;private_edit(mqtt_live_password,L"Пароль",y,36,ES_PASSWORD|ES_AUTOHSCROLL,4096);y+=44;}
        auto start=button("Подключить",0,y,w,40,[this,ctx]{start_guided_mqtt(ctx);},true,nullptr,26208);EnableWindow(start,scoped_mqtt_transport_allowed(ctx->mode,ctx->required_tls)&&ctx->auth!=ScopedMqttAuth::unspecified&&!ctx->consent_pending&&guided_mqtt_cleanup_ready()&&guided_mqtt_manual_idle());y+=48;label("Объявление не подтверждает доступность. Ввод очищается при выборе режима, перестройке окна и подтверждении. Без автодействий.",0,y,w,60,13,false,false,palette.muted);return y+66;}
    button("Отключить",0,y,w,36,[this,ctx]{if(ctx==guided_mqtt){revoke_guided_mqtt();build();}},true,nullptr,26208);y+=42;
    GuidedMqttStateCopy s{ctx->client->state()};auto status=label(guided_mqtt_status(s.value),0,y,w,64,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,26223);y+=70;if(!ctx->ticket.authenticated())return y+8;
    private_edit(mqtt_live_filter,L"Фильтр подписки / отписки",y,36,ES_AUTOHSCROLL,512);y+=42;
    auto sub=button("Подписаться",0,y,half,38,[this,ctx]{send_guided_mqtt(ctx,ScopedMqttOperation::subscribe,false);},true,nullptr,26219);auto unsub=button("Отписаться",half+8,y,half,38,[this,ctx]{send_guided_mqtt(ctx,ScopedMqttOperation::unsubscribe,false);},false,nullptr,26220);y+=46;
    private_edit(mqtt_live_topic,L"Точная тема публикации",y,36,ES_AUTOHSCROLL,512);y+=42;label("Сообщение (UTF-8; пустое допустимо)",0,y,w,25,13);y+=29;private_edit(mqtt_live_payload,L"",y,70,ES_MULTILINE|WS_VSCROLL|ES_AUTOVSCROLL,32768);y+=78;
    auto pub=button("QoS 0 без Retain",0,y,half,38,[this,ctx]{send_guided_mqtt(ctx,ScopedMqttOperation::publish,false);},false,nullptr,26221);auto ret=button("QoS 0 с Retain",half+8,y,half,38,[this,ctx]{send_guided_mqtt(ctx,ScopedMqttOperation::publish,true);},false,nullptr,26222);y+=46;
    for(auto c:{sub,unsub,pub,ret,guided_mqtt_field(mqtt_live_filter,ctx),guided_mqtt_field(mqtt_live_topic,ctx),guided_mqtt_field(mqtt_live_payload,ctx)})if(c)EnableWindow(c,!s.value.operation_pending&&!ctx->consent_pending);
    label("События · ограниченный предпросмотр, без истории и копирования",0,y,w,35,13,true);y+=40;private_edit(mqtt_live_output,L"",y,180,ES_READONLY|ES_MULTILINE|WS_VSCROLL|ES_AUTOVSCROLL,131072);y+=188;if(!show_guided_mqtt_output(ctx,s.value))revoke_guided_mqtt();return y+8;
}
