// Included in App. UI owns the exact context; the worker owns only a shared
// immutable receipt/ticket and its native client. No generic draft capture.
bool guided_ssh_view(){return root==1&&state().page=="ssh-live";}
bool guided_ssh_current(const std::shared_ptr<GuidedSsh>& ctx){
    if(!ctx||ctx!=guided_ssh||!guided_ssh_view()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||!ctx->ticket.valid(GetTickCount64())||!network_ui_fresh()||(route_busy()&&route_phase!=RouteHostPhase::ready))return false;
    auto owner=ctx->owner;
    {std::lock_guard lock(ctx->mutex);
        // Connecting/probing has no active client yet. Once confirmed, a
        // missing/disconnected native client or revoked exact lease is terminal.
        const bool authenticated=ctx->ticket.authenticated();
        if(!ssh_live_native_current(authenticated,ctx->client!=nullptr,ctx->lease!=nullptr,ctx->lease&&ctx->lease->revoked(),ctx->client&&ctx->client->connected()))return false;
        if(authenticated)owner.expires_ms=(std::numeric_limits<std::uint64_t>::max)();
    }
    return ctx->ticket.valid(GetTickCount64())&&guided_scope_matches(owner,network_scope_ui);
}
static void wipe_live_ssh_text(std::string& value)noexcept{if(!value.empty())SecureZeroMemory(value.data(),value.size());value.clear();}
static void wipe_live_ssh_files(SftpList& files)noexcept{
    wipe_live_ssh_text(files.root);wipe_live_ssh_text(files.path);for(auto& entry:files.entries){wipe_live_ssh_text(entry.name);wipe_live_ssh_text(entry.path);}files={};
}
static void wipe_live_ssh_wide(std::wstring& value)noexcept{
    if(!value.empty())SecureZeroMemory(value.data(),value.size()*sizeof(wchar_t));value.clear();
}
struct GuidedSshText {
    std::string value;
    explicit GuidedSshText(std::string text):value(std::move(text)){}
    ~GuidedSshText(){wipe_live_ssh_text(value);}
};
struct GuidedSshWide {
    std::wstring value;
    ~GuidedSshWide(){wipe_live_ssh_wide(value);}
};
struct GuidedSshDraft {
    std::shared_ptr<GuidedSsh> owner;
    std::array<GuidedSshWide,5> fields;
    GuidedSshDraft()=default;
    GuidedSshDraft(const GuidedSshDraft&)=delete;GuidedSshDraft& operator=(const GuidedSshDraft&)=delete;
};
static constexpr std::array<int,5> guided_ssh_edit_ids{26062,26063,26064,26066,26068};
bool guided_ssh_preserve(const std::shared_ptr<GuidedSsh>& ctx,bool same_page){
    return ssh_live_preserve_draft(ctx&&ctx==guided_ssh,same_page,ctx&&guided_ssh_current(ctx),running||guided_ssh_work!=nullptr);
}
void capture_guided_ssh_draft(GuidedSshDraft& draft){
    if(rendered_root!=1||rendered_page!="ssh-live")return;
    auto ctx=rendered_guided_ssh.lock();const bool preserve=guided_ssh_preserve(ctx,guided_ssh_view());
    if(preserve)draft.owner=std::move(ctx);
    for(std::size_t i=0;i<guided_ssh_edit_ids.size();++i)if(auto field=GetDlgItem(viewport,guided_ssh_edit_ids[i])){
        if(preserve){const int length=GetWindowTextLengthW(field);if(length>0&&length<=4096){auto& text=draft.fields[i].value;text.resize(static_cast<std::size_t>(length)+1,0);if(GetWindowTextW(field,text.data(),length+1)!=length)wipe_live_ssh_wide(text);}}
        // Clear original control before destroying its HWND even on operations,
        // new owner or transition. Nothing enters generic inputs.
        SetWindowTextW(field,L"");
    }
}
void restore_guided_ssh_draft(GuidedSshDraft& draft){
    const bool preserve=guided_ssh_preserve(draft.owner,guided_ssh_view());
    for(std::size_t i=0;i<guided_ssh_edit_ids.size();++i){auto& text=draft.fields[i].value;if(preserve&&!text.empty())if(auto field=GetDlgItem(viewport,guided_ssh_edit_ids[i]))SetWindowTextW(field,text.c_str());wipe_live_ssh_wide(text);}
    draft.owner.reset();
}
struct GuidedSshDisplay {
    SshHostKey observed;SftpList files;std::string note,output;
    ~GuidedSshDisplay(){wipe_live_ssh_text(observed.fingerprint);wipe_live_ssh_text(observed.algorithm);wipe_live_ssh_files(files);wipe_live_ssh_text(note);wipe_live_ssh_text(output);}
};
bool guided_ssh_cleanup_ready(){
    if(!guided_ssh_cleanup.joinable())return true;if(!guided_ssh_cleanup_done.load())return false;
    guided_ssh_cleanup.join();return true;
}
void reap_guided_ssh(const std::shared_ptr<GuidedSsh>& ctx){
    if(!ctx||!guided_ssh_cleanup_ready())return;
    {std::lock_guard lock(ctx->mutex);if(!ctx->client)return;}
    guided_ssh_cleanup_done=false;
    try{guided_ssh_cleanup=std::jthread([ctx,done=&guided_ssh_cleanup_done]{
        std::shared_ptr<SshClient> client;{std::lock_guard lock(ctx->mutex);client=std::move(ctx->client);}
        client.reset();done->store(true);
    });}catch(...){guided_ssh_cleanup_done=true;} // retain ownership; retry before subsequent session
}
void revoke_guided_ssh(){
    const auto ctx=guided_ssh;if(!ctx)return;const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    std::shared_ptr<SshScopeLease> lease;{std::lock_guard lock(ctx->mutex);lease=ctx->lease;wipe_live_ssh_text(ctx->observed.fingerprint);wipe_live_ssh_text(ctx->observed.algorithm);wipe_live_ssh_text(ctx->output);wipe_live_ssh_files(ctx->files);ctx->note.clear();ctx->key_file.clear();}
    if(lease)lease->revoke();
    if(guided_ssh_work==ctx&&running&&worker.joinable())worker.request_stop();
    if(fresh&&rendered_root==1&&rendered_page=="ssh-live"){
        // Revoke native visible text and row callbacks immediately, including
        // dynamic SFTP names, not only the fixed credential/output edits.
        for(auto control:widgets)if(IsWindow(control)&&GetParent(control)==viewport){SetWindowTextW(control,L"");actions.erase(GetDlgCtrlID(control));EnableWindow(control,FALSE);}
        if(guided_ssh_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }
    reap_guided_ssh(ctx);
}
void guard_guided_ssh(){
    auto ctx=guided_ssh;if(!ctx||guided_ssh_current(ctx))return;
    if(ctx->ticket.authenticated()&&ctx->final_status.empty())ctx->final_status="Текущий нативный сеанс или локальный путь больше не подтверждён";
    revoke_guided_ssh();
    if(!guided_ssh_view()&&!guided_ssh_work&&guided_ssh_cleanup_ready()){
        bool empty=false;{std::lock_guard lock(ctx->mutex);empty=!ctx->client;}
        if(empty)guided_ssh.reset();
    }
}
bool guided_ssh_can_enter_manual(){
    if(!guided_ssh)return guided_ssh_cleanup_ready();
    auto ctx=guided_ssh;revoke_guided_ssh();if(!guided_ssh_cleanup_ready())return false;
    bool empty=false;{std::lock_guard lock(ctx->mutex);empty=!ctx->client;}
    return empty;
}
bool guided_ssh_idle(const std::shared_ptr<GuidedSsh>& ctx,bool auth=false){
    if(!guided_ssh_current(ctx)){if(ctx==guided_ssh)revoke_guided_ssh();return false;}
    if(!wifi_idle())return false;
    if(auth){std::lock_guard lock(ctx->mutex);return ctx->ticket.authenticated()&&ctx->client&&ctx->client->connected();}
    return ctx->ticket.can_probe(GetTickCount64());
}
using GuidedSshOperation=std::function<void(GuidedSsh&,std::stop_token)>;
void launch_guided_ssh(const std::shared_ptr<GuidedSsh>& ctx,std::string title,GuidedSshOperation op){
    if(!guided_ssh_current(ctx)||!wifi_idle()){if(ctx==guided_ssh)revoke_guided_ssh();return;}
    if(worker.joinable())worker.join();
    Report initial;initial.title="SSH/SFTP · "+title;initial.target="local://ssh-live";initial.route="Точный выбранный локальный интерфейс · SSH с проверкой ключа";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
    {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
    guided_ssh_work=ctx;++report_generation;running=true;done=false;ssh_busy=true;
    try{worker=std::jthread([this,ctx,op=std::move(op),initial](std::stop_token stop){
        Report r=initial;
        try{
            if(!ctx->ticket.valid(GetTickCount64())||stop.stop_requested())throw std::runtime_error("scope");
            op(*ctx,stop);
            if(!ctx->ticket.valid(GetTickCount64())||stop.stop_requested())throw std::runtime_error("scope");
            r.state=TaskState::completed;r.result="ssh_scoped_ok";r.facts={{"SSH/SFTP","observed","Ответ точного локального сеанса; содержимое не сохраняется",0}};
        }catch(...){
            r.state=stop.stop_requested()||!ctx->ticket.valid(GetTickCount64())?TaskState::cancelled:TaskState::failed;r.result=r.state==TaskState::cancelled?"ssh_scoped_cancelled":"ssh_scoped_failed";
            r.facts={{"SSH/SFTP","error","Операция не подтверждена; удалённое действие могло уже произойти. Содержимое не сохраняется.",0}};
            ctx->ticket.revoke();std::shared_ptr<SshScopeLease> lease;{std::lock_guard lock(ctx->mutex);lease=ctx->lease;}if(lease)lease->revoke();
        }
        r.finished=utc_now();{std::lock_guard lock(ctx->mutex);ctx->pending_report=std::move(r);}done=true;PostMessageW(hwnd,done_message,0,0);
    });}catch(...){ctx->ticket.revoke();initial.state=TaskState::failed;initial.result="ssh_scoped_failed";initial.finished=utc_now();{std::lock_guard lock(ctx->mutex);ctx->pending_report=std::move(initial);}done=true;PostMessageW(hwnd,done_message,0,0);}
    tray();build();
}
void finish_guided_ssh(){
    auto ctx=std::move(guided_ssh_work);if(!ctx)return;
    const auto initial=snapshot();if(initial.target!="local://ssh-live")return;
    std::optional<Report> receipt;{std::lock_guard lock(ctx->mutex);receipt=std::move(ctx->pending_report);ctx->pending_report.reset();}
    const bool current=guided_ssh_current(ctx)&&!worker.get_stop_token().stop_requested();
    const bool same_receipt=receipt&&receipt->id==initial.id;auto r=same_receipt?std::move(*receipt):initial;
    if(!same_receipt||!current||r.state!=TaskState::completed){
        if(ctx==guided_ssh)revoke_guided_ssh();
        if(r.state!=TaskState::failed){r.state=TaskState::cancelled;r.result="ssh_scoped_cancelled";r.facts={{"SSH/SFTP","error","Результат отозван; операция не подтверждена. Удалённое действие могло уже произойти.",0}};}
        r.finished=utc_now();ctx->final_status=(r.state==TaskState::failed?"Операция не подтверждена":"Локальный сеанс остановлен")+std::string(" · №")+std::to_string(r.id);
    }
    {std::lock_guard lock(live_mutex);live=std::move(r);}
}
void open_lan_ssh(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||!snapshot||!lan_ssh_draft_allowed(declaration,host,declaration.port)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    bool manual_active=false;{std::lock_guard lock(ssh_mutex);manual_active=ssh_client&&ssh_client->connected();}if(manual_active){MessageBoxW(hwnd,L"Сначала явно отключите ручной SSH-сеанс.",L"SSH/SFTP",MB_OK);return;}
    if(guided_ssh){revoke_guided_ssh();if(!guided_ssh_cleanup_ready()){MessageBoxW(hwnd,L"Дождитесь освобождения предыдущего локального SSH-сеанса.",L"SSH/SFTP",MB_OK);return;}std::lock_guard lock(guided_ssh->mutex);if(guided_ssh->client)return;}
    owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_ssh=std::make_shared<GuidedSsh>(*owner,declaration.port);push("ssh-live");
}
std::shared_ptr<SshScopeLease> guided_ssh_lease(const std::shared_ptr<GuidedSsh>& ctx){
    const std::weak_ptr<GuidedSsh> weak=ctx;
    auto lease=SshScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak]{auto owner=weak.lock();return owner&&owner->ticket.valid(GetTickCount64());});
    {std::lock_guard lock(ctx->mutex);if(!ctx->ticket.valid(GetTickCount64())){lease->revoke();throw std::runtime_error("Локальный контекст отозван");}ctx->lease=lease;}
    return lease;
}
void probe_guided_ssh(const std::shared_ptr<GuidedSsh>& ctx){
    if(!guided_ssh_idle(ctx))return;
    if(MessageBoxW(hwnd,L"Получить ключ только выбранного локального SSH-сервера? Учётные данные не отправляются.",L"SSH/SFTP",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES||!guided_ssh_idle(ctx))return;
    auto lease=guided_ssh_lease(ctx);
    launch_guided_ssh(ctx,"Проверка ключа",[lease](GuidedSsh& state,std::stop_token stop){auto key=SshClient::probe_scoped(lease,stop);std::lock_guard lock(state.mutex);if(state.ticket.valid(GetTickCount64())&&!stop.stop_requested()){state.observed=std::move(key);state.note="Ключ наблюдался без авторизации. Сверьте независимо и введите проверенный отпечаток.";}});
}
void connect_guided_ssh(const std::shared_ptr<GuidedSsh>& ctx){
    if(!guided_ssh_idle(ctx))return;
    auto pin=std::make_shared<GuidedSshText>(trim(take_gateway_input(26062)));auto auth=std::make_shared<SshAuth>();auth->user=trim(take_gateway_input(26063));auth->secret=take_gateway_input(26064);
    {std::lock_guard lock(ctx->mutex);auth->private_key=ctx->key_file;if(!ssh_pin_valid(pin->value)||!ssh_pin_matches(pin->value,ctx->observed.fingerprint))throw std::invalid_argument("Введите независимо проверенный SHA256, совпадающий с наблюдаемым ключом.");}
    if(auth->user.empty())throw std::invalid_argument("Введите логин");
    if(MessageBoxW(hwnd,wide("Подключиться к "+ctx->owner.target+":"+std::to_string(ctx->port)+" через выбранный физический интерфейс? Учётные данные будут использованы только после новой проверки пути и совпадения ключа этого же сокета.").c_str(),L"SSH/SFTP",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES||!guided_ssh_idle(ctx))return;
    auto lease=guided_ssh_lease(ctx);if(!ctx->ticket.begin_auth(GetTickCount64())){revoke_guided_ssh();return;}
    {std::lock_guard lock(ctx->mutex);ctx->key_file.clear();}
    launch_guided_ssh(ctx,"Вход",[lease,pin=std::move(pin),auth](GuidedSsh& state,std::stop_token stop)mutable{
        auto client=SshClient::connect_scoped(lease,std::move(pin->value),[auth]{return std::move(*auth);},stop);auto key=client->key();std::lock_guard lock(state.mutex);
        if(!state.ticket.finish_auth(GetTickCount64())||stop.stop_requested()){lease->revoke();throw std::runtime_error("scope");}
        state.client=std::move(client);state.observed=std::move(key);state.note="Точный локальный SSH-сеанс подтверждён.";
    });
}
using GuidedClientOperation=std::function<void(GuidedSsh&,SshClient&,std::stop_token)>;
void guided_ssh_action(const std::shared_ptr<GuidedSsh>& ctx,std::string title,GuidedClientOperation operation){
    if(!guided_ssh_idle(ctx,true))return;
    launch_guided_ssh(ctx,std::move(title),[operation=std::move(operation)](GuidedSsh& state,std::stop_token stop){std::shared_ptr<SshClient> client;{std::lock_guard lock(state.mutex);client=state.client;}if(!client||!client->connected()||!state.ticket.authenticated())throw std::runtime_error("scope");operation(state,*client,stop);});
}
void guided_list(const std::shared_ptr<GuidedSsh>& ctx,std::string path,bool root=false){
    guided_ssh_action(ctx,"Каталог SFTP",[path=std::move(path),root](GuidedSsh& state,SshClient& client,std::stop_token stop){
        auto files=root?client.open_files(path.empty()?std::nullopt:std::optional<std::string>(path),stop):client.list(path,stop);std::lock_guard lock(state.mutex);if(state.ticket.authenticated()&&!stop.stop_requested()){wipe_live_ssh_files(state.files);state.files=std::move(files);state.note="Каталог получен.";}else wipe_live_ssh_files(files);
    });
}
void guided_change(const std::shared_ptr<GuidedSsh>& ctx,std::string title,std::string directory,std::function<void(SshClient&,std::stop_token)> op){
    guided_ssh_action(ctx,std::move(title),[directory=std::move(directory),op=std::move(op)](GuidedSsh& state,SshClient& client,std::stop_token stop){
        op(client,stop);auto files=client.list(directory,stop);std::lock_guard lock(state.mutex);if(state.ticket.authenticated()&&!stop.stop_requested()){wipe_live_ssh_files(state.files);state.files=std::move(files);state.note="Ответ получен; каталог обновлён.";}else wipe_live_ssh_files(files);
    });
}
float guided_ssh_screen(float w){
    auto ctx=guided_ssh;float y=8;const auto half=(w-8)/2;label("SSH / SFTP · объявленный сервис",0,y,w,32,18,true);y+=36;
    if(!ctx||!guided_ssh_current(ctx)){
        label((ctx&&!ctx->final_status.empty()?ctx->final_status+". ":std::string{})+"Локальный контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического входа нет.",0,y,w,78,14,false,false,palette.muted);y+=84;
        button("Моя сеть",0,y,w,38,[this]{revoke_guided_ssh();push("tool:devices");},true);return y+46;
    }
    auto field=[&](int id,const std::string& text,const wchar_t* cue,float x,float yy,float width,DWORD flags=0){auto c=widget(L"EDIT",text,id,x,yy,width,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|flags);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,4096,0);if(cue)SendMessageW(c,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(cue));return c;};
    field(26060,ctx->owner.target,nullptr,0,y,w-100,ES_READONLY);field(26061,std::to_string(ctx->port),nullptr,w-92,y,92,ES_READONLY);y+=44;
    label("Только этот IPv4 и порт · привязка физического интерфейса. Объявление не подтверждает подлинность. Вход один раз.",0,y,w,54,13,false,false,palette.muted);y+=58;
    const bool busy=running&&guided_ssh_work==ctx;if(busy){button("Остановить локальную операцию",0,y,w,38,[this,ctx]{if(guided_ssh_work==ctx&&guided_ssh==ctx){revoke_guided_ssh();build();}},true);return y+46;}
    GuidedSshDisplay display;auto& observed=display.observed;auto& files=display.files;auto& note=display.note;auto& output=display.output;bool has_key=false,connected=false;
    {std::lock_guard lock(ctx->mutex);connected=ctx->ticket.authenticated()&&ctx->client&&ctx->client->connected();note=ctx->note;has_key=!ctx->key_file.empty();if(!connected)observed=ctx->observed;else if(ctx->file_mode)files=ctx->files;else output=ctx->output;}
    button("Закрыть локальный контекст",0,y,w,36,[this,ctx]{if(guided_ssh==ctx){revoke_guided_ssh();build();}});y+=42;
    if(!connected){
        auto probe=button("Получить отпечаток без входа",0,y,w,36,[this,ctx]{probe_guided_ssh(ctx);},true,nullptr,26069);EnableWindow(probe,guided_ssh_idle(ctx));y+=42;
        if(!observed.fingerprint.empty()){label("Наблюдаемый ключ · не проверен пользователем",0,y,w,26,13,true);y+=28;field(26065,observed.fingerprint,nullptr,0,y,w,ES_READONLY);y+=42;}
        field(26062,"",L"Независимо проверенный SHA256:…",0,y,w);y+=42;field(26063,"",L"Логин",0,y,w);y+=42;
        field(26064,"",has_key?L"Пароль ключа (если есть)":L"Пароль",0,y,w,ES_PASSWORD);y+=42;
        button("Выбрать ключ RSA/ECDSA",0,y,half,34,[this,ctx]{if(!guided_ssh_idle(ctx))return;auto path=file_dialog(false,L"Файлы ключей\0*.*\0\0",nullptr);if(!path.empty()&&guided_ssh_idle(ctx)){if(auto password=GetDlgItem(viewport,26064))SetWindowTextW(password,L"");{std::lock_guard lock(ctx->mutex);ctx->key_file=std::move(path);}build();}});
        button("Вход с паролем",half+8,y,half,34,[this,ctx]{if(!guided_ssh_idle(ctx))return;bool changed=false;{std::lock_guard lock(ctx->mutex);changed=!ctx->key_file.empty();ctx->key_file.clear();}if(changed){if(auto password=GetDlgItem(viewport,26064))SetWindowTextW(password,L"");build();}});y+=40;
        if(has_key){label("Ключ выбран в текущем сеансе",0,y,w,25,12);y+=28;}
        auto connect=button("Подключиться",0,y,w,38,[this,ctx]{connect_guided_ssh(ctx);},true,nullptr,26070);EnableWindow(connect,!observed.fingerprint.empty()&&guided_ssh_idle(ctx));y+=44;
        label((note.empty()?"Сначала получите ключ и сверьте его независимо.":note)+std::string(" Ввод очищается при проверке/входе; при смене способа входа очищается пароль."),0,y,w,78,13,false,false,palette.muted);return y+84;
    }
    button("Команды",0,y,half,34,[this,ctx]{if(guided_ssh_idle(ctx,true)){ctx->file_mode=false;build();}},!ctx->file_mode);
    button("SFTP — файлы",half+8,y,half,34,[this,ctx]{if(guided_ssh_idle(ctx,true)){ctx->file_mode=true;build();}},ctx->file_mode);y+=40;
    if(!note.empty()){label(note,0,y,w,30,13,false,false,palette.muted);y+=34;}
    if(!ctx->file_mode){
        field(26066,"",L"Команда для вашего сервера",0,y,w-100);
        button("Выполнить",w-92,y,92,36,[this,ctx]{if(!guided_ssh_idle(ctx,true))return;auto command=std::make_shared<GuidedSshText>(take_gateway_input(26066));if(command->value.empty())return;if(MessageBoxW(hwnd,L"Выполнить введённую вами команду на проверенном сервере?",L"SSH",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES||!guided_ssh_idle(ctx,true))return;
            guided_ssh_action(ctx,"Команда",[command=std::move(command)](GuidedSsh& state,SshClient& client,std::stop_token stop)mutable{auto r=client.exec(std::move(command->value),stop);std::lock_guard lock(state.mutex);if(state.ticket.authenticated()&&!stop.stop_requested()){wipe_live_ssh_text(state.output);state.output=std::move(r.output);state.note=r.exit_status?"Код завершения: "+std::to_string(*r.exit_status):"Вывод получен; код не передан.";}else wipe_live_ssh_text(r.output);});},true);y+=44;
        auto con=widget(L"EDIT","",26067,0,y,w,220,WS_TABSTOP|WS_BORDER|WS_VSCROLL|ES_MULTILINE|ES_READONLY);SendMessageW(con,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(con,EM_SETLIMITTEXT,4*1024*1024,0);GuidedSshWide rendered;rendered.value=wide(output);SetWindowTextW(con,rendered.value.c_str());return y+230;
    }
    if(files.root.empty()){field(26068,"",L"Корень каталога, пусто — домашний",0,y,w);y+=42;button("Открыть SFTP",0,y,w,38,[this,ctx]{if(guided_ssh_idle(ctx,true))guided_list(ctx,trim(take_gateway_input(26068)),true);},true);return y+46;}
    label(files.path,0,y,w,30,14,true);y+=34;
    button("Вверх",0,y,half,34,[this,ctx,dir=ssh_parent(files.root,files.path)]{guided_list(ctx,dir);});button("Обновить",half+8,y,half,34,[this,ctx,dir=files.path]{guided_list(ctx,dir);},true);y+=40;
    field(26068,"",L"Имя новой папки / новое имя",0,y,w-112);button("Новая папка",w-104,y,104,36,[this,ctx,dir=files.path]{if(!guided_ssh_idle(ctx,true))return;auto name=trim(take_gateway_input(26068));if(name.empty())return;if(MessageBoxW(hwnd,L"Создать указанную папку на сервере?",L"SFTP",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES&&guided_ssh_idle(ctx,true))guided_change(ctx,"Создание папки",dir,[dir,name](SshClient& c,std::stop_token s){c.mkdir(dir,name,s);});});y+=42;
    button("Загрузить файл",0,y,w,36,[this,ctx,dir=files.path]{if(!guided_ssh_idle(ctx,true))return;auto path=file_dialog(false,L"Все файлы\0*.*\0\0",nullptr);if(path.empty()||!guided_ssh_idle(ctx,true))return;if(MessageBoxW(hwnd,L"Передать выбранный файл? Перезапись запрещена.",L"SFTP",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES&&guided_ssh_idle(ctx,true))guided_change(ctx,"Загрузка",dir,[dir,path](SshClient& c,std::stop_token s){(void)c.upload(dir,path,s);});},true);y+=42;
    const auto pages=std::max<std::size_t>(1,(files.entries.size()+11)/12);ctx->page=std::min(ctx->page,pages-1);label("Объектов: "+std::to_string(files.entries.size())+" · "+std::to_string(ctx->page+1)+"/"+std::to_string(pages),0,y,w,28,14,true);y+=32;
    for(std::size_t i=ctx->page*12;i<std::min(files.entries.size(),(ctx->page+1)*12);++i){const auto entry=files.entries[i];
        tile(entry.name,entry.directory?"Папка":"Файл",0,y,w-152,54,[this,ctx,entry]{if(!guided_ssh_idle(ctx,true))return;if(entry.directory){guided_list(ctx,entry.path);return;}auto path=file_dialog(true,L"Все файлы\0*.*\0\0",nullptr);if(!path.empty()&&guided_ssh_idle(ctx,true))guided_ssh_action(ctx,"Скачивание",[entry,path](GuidedSsh& state,SshClient& c,std::stop_token s){auto n=c.download(entry,path,s);std::lock_guard lock(state.mutex);if(state.ticket.authenticated()&&!s.stop_requested())state.note="Сохранено "+std::to_string(n)+" байт.";});});
        button("Имя",w-144,y,64,54,[this,ctx,entry,dir=files.path]{if(!guided_ssh_idle(ctx,true))return;auto name=trim(take_gateway_input(26068));if(name.empty())return;if(MessageBoxW(hwnd,L"Переименовать без замены?",L"SFTP",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES&&guided_ssh_idle(ctx,true))guided_change(ctx,"Переименование",dir,[entry,name](SshClient& c,std::stop_token s){c.rename(entry,name,s);});});
        button("Удалить",w-74,y,74,54,[this,ctx,entry,dir=files.path]{if(!guided_ssh_idle(ctx,true))return;if(MessageBoxW(hwnd,(L"Удалить на сервере: "+wide(entry.name)+L"? Отмена невозможна.").c_str(),L"SFTP",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES&&guided_ssh_idle(ctx,true))guided_change(ctx,"Удаление",dir,[entry](SshClient& c,std::stop_token s){c.remove(entry,s);});});y+=61;
    }
    if(ctx->page)button("Назад",0,y,half,32,[this,ctx]{if(guided_ssh_idle(ctx,true)){--ctx->page;build();}});if(ctx->page+1<pages)button("Далее",half+8,y,half,32,[this,ctx]{if(guided_ssh_idle(ctx,true)){++ctx->page;build();}});return y+40;
}
