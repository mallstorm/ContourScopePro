// Included in App. UI owns the exact visible declaration and each operation
// serial. Worker uses the existing joined report lifecycle and a weak atomic
// ticket owner only; no result/credential in generic capture or report history.
bool guided_snmp_view(){return root==1&&state().page=="snmp-live";}
bool guided_snmp_current(const std::shared_ptr<GuidedSnmp>& ctx){
    return ctx&&ctx==guided_snmp&&guided_snmp_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)&&ctx->ticket.valid(GetTickCount64())&&network_ui_fresh()&&(!route_busy()||route_phase==RouteHostPhase::ready)&&guided_scope_matches(ctx->owner,network_scope_ui);
}
bool guided_snmp_idle(const std::shared_ptr<GuidedSnmp>& ctx){
    return guided_snmp_current(ctx)&&ctx->ticket.idle_serial(GetTickCount64())&&!guided_snmp_work&&wifi_idle();
}
static constexpr wchar_t guided_snmp_result_property[]=L"ContourScopedSnmpResultOwner";
void clear_guided_snmp_rendered_results(const std::shared_ptr<GuidedSnmp>& expected={}){
    // Retain the exact old generation only as long as its HWNDs are rendered.
    // Move the registry out before synchronous WM_SETTEXT callbacks.
    auto owner=guided_snmp_result_owner;if(expected&&owner!=expected)return;
    auto controls=std::move(guided_snmp_result_controls);guided_snmp_result_controls.clear();guided_snmp_result_owner.reset();
    for(const auto& [control,id]:controls){
        const bool live=IsWindow(control)!=FALSE;
        if(live&&snmp_live_result_control_matches(bool(owner),live,GetParent(control)==viewport,GetDlgCtrlID(control)==id,GetPropW(control,guided_snmp_result_property)==reinterpret_cast<HANDLE>(owner.get()))){
            const bool blanked=SetWindowTextW(control,L"")!=FALSE;RemovePropW(control,guided_snmp_result_property);if(!blanked&&IsWindow(control))DestroyWindow(control);
        }
    }
}
bool tag_guided_snmp_result(HWND control,const std::shared_ptr<GuidedSnmp>& ctx){
    // Register the empty control before sending any raw value/identifier.
    if(!guided_snmp_current(ctx)||!IsWindow(control)||GetParent(control)!=viewport||(guided_snmp_result_owner&&guided_snmp_result_owner!=ctx))return false;
    if(!SetPropW(control,guided_snmp_result_property,reinterpret_cast<HANDLE>(ctx.get())))return false;
    try{guided_snmp_result_controls.emplace_back(control,GetDlgCtrlID(control));guided_snmp_result_owner=ctx;return true;}
    catch(...){RemovePropW(control,guided_snmp_result_property);return false;}
}
bool show_guided_snmp_result_text(HWND control,const std::shared_ptr<GuidedSnmp>& ctx,const std::string& value){
    // If the deadline expires during layout, leave new controls empty and
    // request the normal revoked-context rebuild rather than throw through it.
    if(tag_guided_snmp_result(control,ctx))try{
        GuidedSshWide shown;shown.value=wide(value);
        if(guided_snmp_current(ctx)&&guided_snmp_result_owner==ctx&&IsWindow(control)&&GetParent(control)==viewport&&GetPropW(control,guided_snmp_result_property)==reinterpret_cast<HANDLE>(ctx.get())&&SetWindowTextW(control,shown.value.c_str()))return true;
    }catch(...){}
    revoke_guided_snmp_context(ctx);return false;
}
void revoke_guided_snmp_context(const std::shared_ptr<GuidedSnmp>& ctx){
    if(!ctx)return;
    const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    if(ctx->lease)ctx->lease->revoke();
    if(guided_snmp_work==ctx&&running&&worker.joinable())worker.request_stop();
    clear_guided_snmp_rendered_results(ctx);clear_snmp_rows(ctx->result);ctx->result={};wipe_live_ssh_text(ctx->result_oid);wipe_live_ssh_text(ctx->oid_draft);
    {std::lock_guard lock(ctx->mutex);if(ctx->pending){clear_snmp_rows(ctx->pending->scan);ctx->pending.reset();}}
    if(fresh&&ctx==guided_snmp&&((rendered_root==1&&rendered_page=="snmp-live")||(rebuilding&&guided_snmp_view()))){
        // Clear all rendered data and secret fields synchronously before any
        // subsequent HWND rebuild or hidden-window restore.
        for(auto control:widgets)if(IsWindow(control)&&GetParent(control)==viewport){SetWindowTextW(control,L"");actions.erase(GetDlgCtrlID(control));EnableWindow(control,FALSE);}
        if(guided_snmp_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }
}
void revoke_guided_snmp(){auto ctx=guided_snmp;revoke_guided_snmp_context(ctx);}
void guard_guided_snmp(){
    auto ctx=guided_snmp;if(!ctx||guided_snmp_current(ctx))return;
    revoke_guided_snmp();if(!guided_snmp_view()&&!guided_snmp_work)guided_snmp.reset();
}
struct GuidedSnmpDraft {std::shared_ptr<GuidedSnmp> owner;std::array<GuidedSshWide,2> fields;std::array<bool,2> captured{};};
static constexpr std::array<int,2> guided_snmp_edit_ids{26114,26115};
bool guided_snmp_preserve(const std::shared_ptr<GuidedSnmp>& ctx){
    return ctx&&guided_snmp_current(ctx)&&ctx->ticket.idle_serial(GetTickCount64())&&!guided_snmp_work;
}
void capture_guided_snmp_draft(GuidedSnmpDraft& draft){
    if(rendered_root!=1||rendered_page!="snmp-live")return;
    auto ctx=rendered_guided_snmp.lock();const bool preserve=guided_snmp_preserve(ctx);if(preserve)draft.owner=ctx;
    for(std::size_t i=0;i<guided_snmp_edit_ids.size();++i)if(auto field=GetDlgItem(viewport,guided_snmp_edit_ids[i])){
        if(preserve){int n=GetWindowTextLengthW(field);if(n>=0&&n<=(i?1600:128)){auto& text=draft.fields[i].value;text.resize(static_cast<std::size_t>(n)+1,0);if(GetWindowTextW(field,text.data(),n+1)==n)draft.captured[i]=true;else wipe_live_ssh_wide(text);}}
        SetWindowTextW(field,L"");
    }
}
void restore_guided_snmp_draft(GuidedSnmpDraft& draft){
    const bool preserve=guided_snmp_preserve(draft.owner);
    for(std::size_t i=0;i<guided_snmp_edit_ids.size();++i){auto& text=draft.fields[i].value;if(preserve&&draft.captured[i])if(auto field=GetDlgItem(viewport,guided_snmp_edit_ids[i]))SetWindowTextW(field,text.c_str());wipe_live_ssh_wide(text);}
    draft.owner.reset();
}
void open_lan_snmp(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||guided_snmp_work||!snapshot||!lan_snmp_draft_allowed(declaration,host,declaration.port)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    revoke_guided_snmp();owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_snmp=std::make_shared<GuidedSnmp>(*owner,declaration.port);push("snmp-live");
}
SnmpOid guided_snmp_oid(const std::shared_ptr<GuidedSnmp>& ctx){
    if(!guided_snmp_current(ctx)||rendered_guided_snmp.lock()!=ctx)throw std::runtime_error("Локальный контекст SNMP изменился");
    auto field=GetDlgItem(viewport,26115);const int n=field?GetWindowTextLengthW(field):0;if(n<=0||n>1600)throw std::invalid_argument("Введите точный числовой OID");
    GuidedSshWide text;text.value.resize(static_cast<std::size_t>(n)+1,0);if(GetWindowTextW(field,text.value.data(),n+1)!=n)throw std::runtime_error("Поле OID изменилось");
    text.value.resize(n);GuidedSshText value(utf8(text.value));return snmp_oid(trim(value.value));
}
void start_guided_snmp(const std::shared_ptr<GuidedSnmp>& ctx,bool walk){
    if(!guided_snmp_idle(ctx)||rendered_guided_snmp.lock()!=ctx)return;
    const auto serial=ctx->ticket.idle_serial(GetTickCount64());const auto oid=guided_snmp_oid(ctx);
    auto word=std::make_shared<GuidedSshText>(take_gateway_input(26114));if(!snmp_live_community_valid(word->value))throw std::invalid_argument("Введите community 1–128 байт без управляющих символов");
    const auto message="SNMP v2c: community передаётся открытым текстом. Подлинность устройства и его модели не подтверждается. Выполнить только "+std::string(walk?"GETNEXT (ветка)":"GET (одно значение)")+" для "+ctx->owner.target+":"+std::to_string(ctx->port)+" UDP, OID "+snmp_oid_text(oid)+"?";
    if(MessageBoxW(hwnd,wide(message).c_str(),L"SNMP · выбранное устройство",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
    if(!guided_snmp_idle(ctx)||rendered_guided_snmp.lock()!=ctx||ctx->ticket.idle_serial(GetTickCount64())!=serial||guided_snmp_oid(ctx)!=oid)return;
    if(worker.joinable())worker.join();
    const auto operation=ctx->ticket.begin(serial,GetTickCount64());if(!operation)return;
    try{
        const std::weak_ptr<GuidedSnmp> weak=ctx;
        auto lease=SnmpScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak,operation]{auto owner=weak.lock();return owner&&owner->ticket.active(operation,GetTickCount64());});
        ctx->lease=lease;ctx->operation=operation;clear_guided_snmp_rendered_results(ctx);wipe_live_ssh_text(ctx->oid_draft);ctx->oid_draft=snmp_oid_text(oid);ctx->page=0;clear_snmp_rows(ctx->result);ctx->result={};wipe_live_ssh_text(ctx->result_oid);
        Report initial;initial.title=walk?"SNMP · локальная ветка":"SNMP · локальное значение";initial.target="local://snmp-live";initial.route="Точный выбранный физический интерфейс · UDP v2c";initial.started=utc_now();initial.state=TaskState::running;persist(initial);
        {std::lock_guard lock(live_mutex);live=initial;live_batch.reset();}
        ctx->report_id=initial.id;guided_snmp_work=ctx;++report_generation;running=true;done=false;
        try{
            worker=std::jthread([this,ctx,lease,word,oid,walk,operation,id=initial.id](std::stop_token stop){
                GuidedSnmpPending pending;pending.operation=operation;pending.report_id=id;
                try{
                    pending.scan=lease->read([word]{std::string value=word->value;wipe_live_ssh_text(word->value);return value;},oid,walk,stop);
                }catch(...){pending.scan.cancelled=stop.stop_requested()||!ctx->ticket.active(operation,GetTickCount64());}
                wipe_live_ssh_text(word->value);
                {std::lock_guard lock(ctx->mutex);
                    if(!ctx->ticket.active(operation,GetTickCount64())||stop.stop_requested()){clear_snmp_rows(pending.scan);pending.scan={};pending.scan.cancelled=true;}
                    if(ctx->pending)clear_snmp_rows(ctx->pending->scan);ctx->pending=std::move(pending);
                }
                done=true;PostMessageW(hwnd,done_message,0,0);
            });
        }catch(...){
            lease->revoke();{std::lock_guard lock(ctx->mutex);ctx->pending.emplace();ctx->pending->operation=operation;ctx->pending->report_id=initial.id;}
            done=true;PostMessageW(hwnd,done_message,0,0);
        }
        tray();build();
    }catch(...){revoke_guided_snmp();throw;}
}
void finish_guided_snmp(){
    auto ctx=std::move(guided_snmp_work);if(!ctx)return;
    auto report=snapshot();if(report.target!="local://snmp-live"||report.id!=ctx->report_id){revoke_guided_snmp_context(ctx);return;}
    std::optional<GuidedSnmpPending> pending;
    {std::lock_guard lock(ctx->mutex);pending=std::move(ctx->pending);ctx->pending.reset();}
    const bool same_report=pending&&pending->report_id==report.id;
    const bool same_operation=pending&&pending->operation==ctx->operation&&ctx->ticket.active(ctx->operation,GetTickCount64());
    const bool accept=snmp_live_finish_allowed(ctx==guided_snmp,same_report,same_operation,guided_snmp_current(ctx),worker.get_stop_token().stop_requested(),!pending||pending->scan.cancelled);
    bool rows=false;
    if(accept){
        rows=snmp_live_rows_allowed(true,pending->scan.complete,pending->scan.capped,bool(ctx->lease),!ctx->lease||ctx->lease->revoked());
    }
    // Linearize the UI publication before transferring any row out of pending.
    if(!accept||!ctx->ticket.finish(ctx->operation,GetTickCount64())||!guided_snmp_current(ctx)){
        if(pending)clear_snmp_rows(pending->scan);revoke_guided_snmp_context(ctx);report.state=TaskState::cancelled;report.result="snmp_scoped_cancelled";report.facts={{"SNMP","error","Локальный запрос отменён; данные не сохранены.",0}};
    }else if(rows){
        clear_snmp_rows(ctx->result);ctx->result=std::move(pending->scan);wipe_live_ssh_text(ctx->result_oid);ctx->result_oid=ctx->oid_draft;ctx->page=0;
        report.state=ctx->result.complete?TaskState::completed:TaskState::failed;report.result=ctx->result.complete?"snmp_scoped_read":"snmp_scoped_capped";
        const auto values=std::count_if(ctx->result.rows.begin(),ctx->result.rows.end(),[](const auto& row){return !row.end;});
        report.facts={{"SNMP","observed","Строк ответа: "+std::to_string(ctx->result.rows.size())+"; значений: "+std::to_string(values)+(ctx->result.capped?"; предел 64, обход неполный":"; ответ на точный запрос")+". Содержимое не сохранено.",0}};
    }else{
        if(pending)clear_snmp_rows(pending->scan);clear_snmp_rows(ctx->result);ctx->result={};ctx->result.note="Ответ не подтверждён. Можно выполнить новый явный запрос в текущем контексте.";wipe_live_ssh_text(ctx->result_oid);
        report.state=TaskState::failed;report.result="snmp_scoped_failed";report.facts={{"SNMP","error","Чтение не подтверждено; данные не сохранены.",0}};
    }
    // Native lease is one-use and no longer owns a socket after joined worker.
    ctx->lease.reset();report.finished=utc_now();{std::lock_guard lock(live_mutex);live=std::move(report);}
}
static const char* guided_snmp_name(const SnmpOid& oid){
    const auto text=snmp_oid_text(oid);
    if(text=="1.3.6.1.2.1.1.1.0")return "Описание (sysDescr)";
    if(text=="1.3.6.1.2.1.1.2.0")return "Идентификатор типа (sysObjectID)";
    if(text=="1.3.6.1.2.1.1.3.0")return "Время работы (sysUpTime)";
    if(text=="1.3.6.1.2.1.1.4.0")return "Контакт (sysContact)";
    if(text=="1.3.6.1.2.1.1.5.0")return "Имя (sysName)";
    if(text=="1.3.6.1.2.1.1.6.0")return "Расположение (sysLocation)";
    if(text=="1.3.6.1.2.1.1.7.0")return "Сервисы (sysServices)";
    return nullptr;
}
float guided_snmp_screen(float w){
    auto ctx=guided_snmp;float y=8;label("SNMP · выбранное локальное устройство",0,y,w,32,18,true);y+=36;
    if(!guided_snmp_current(ctx)){label("Локальный контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического чтения нет.",0,y,w,70,14,false,false,palette.muted);y+=78;button("Моя сеть",0,y,w,38,[this]{revoke_guided_snmp();push("tool:devices");},true);return y+46;}
    auto field=[&](int id,const std::string& text,float x,float yy,float width,DWORD flags){auto c=widget(L"EDIT",text,id,x,yy,width,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|flags);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);return c;};
    field(26112,ctx->owner.target,0,y,w-100,ES_READONLY);field(26113,std::to_string(ctx->port),w-92,y,92,ES_READONLY);y+=44;
    label("Только UDP GET/GETNEXT · SNMP v2c без шифрования и подтверждения личности. До 64 значений, 30 секунд.",0,y,w,62,13,true,false,palette.muted);y+=68;
    if(guided_snmp_work==ctx){
        label("Локальное чтение выполняется…",0,y,w,32,13);y+=36;
        button("Остановить локальное чтение",0,y,w,38,report_cancel_action(ctx->report_id),true,nullptr,26118);return y+46;
    }
    const auto half=(w-8)/2;auto pwd=field(26114,"",0,y,w,ES_PASSWORD);SendMessageW(pwd,EM_SETLIMITTEXT,128,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Community (вводится для каждого чтения)"));y+=42;
    auto oid=field(26115,ctx->oid_draft,0,y,w,0);SendMessageW(oid,EM_SETLIMITTEXT,1600,0);SendMessageW(oid,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Числовой OID"));y+=42;
    auto one=button("Одно значение (GET)",0,y,half,38,[this,ctx]{start_guided_snmp(ctx,false);},false,nullptr,26116);auto all=button("Прочитать ветку",half+8,y,half,38,[this,ctx]{start_guided_snmp(ctx,true);},true,nullptr,26117);EnableWindow(one,guided_snmp_idle(ctx));EnableWindow(all,guided_snmp_idle(ctx));y+=46;
    auto preset=[&](const char* title,const char* value,float x,float yy){button(title,x,yy,half,34,[this,ctx,value]{if(!guided_snmp_idle(ctx))return;if(auto c=GetDlgItem(viewport,26115))SetWindowTextW(c,wide(value).c_str());});};
    preset("Об устройстве","1.3.6.1.2.1.1",0,y);preset("Интерфейсы","1.3.6.1.2.1.2.2.1",half+8,y);y+=40;
    preset("IP-адреса","1.3.6.1.2.1.4.20.1.1",0,y);preset("Хранилища","1.3.6.1.2.1.25.2.3.1",half+8,y);y+=40;
    button("Закрыть локальный контекст",0,y,w,36,[this,ctx]{if(ctx==guided_snmp){revoke_guided_snmp();build();}});y+=42;
    if(!ctx->result.note.empty()){
        label(ctx->result.note+" · строк ответа "+std::to_string(ctx->result.rows.size()),0,y,w,46,13,false,false,palette.muted);y+=52;
    }
    if(!ctx->result_oid.empty()){GuidedSshText text("OID предыдущего явного запроса: "+ctx->result_oid+" · сведения заявлены устройством, не проверены");auto ctl=label("",0,y,w,54,13,true,false,palette.muted);if(!show_guided_snmp_result_text(ctl,ctx,text.value))return y+60;y+=60;}
    const auto pages=std::max<std::size_t>(1,(ctx->result.rows.size()+11)/12);ctx->page=std::min(ctx->page,pages-1);
    for(std::size_t i=ctx->page*12;i<std::min(ctx->result.rows.size(),(ctx->page+1)*12);++i){
        const auto& row=ctx->result.rows[i];panel(0,y,w,93);
        const auto* name=guided_snmp_name(row.oid);GuidedSshText title((name?std::string(name)+" · ":std::string{})+snmp_oid_text(row.oid)+" · "+row.type);auto heading=label("",10,y+5,w-20,28,12,true,true,palette.muted);if(!show_guided_snmp_result_text(heading,ctx,title.value))return y+99;
        // Keep only the current transient native edit and explicitly wiped
        // conversion buffer; no tooltip, generic input, report or export.
        auto value=widget(L"EDIT","",next_id++,10,y+36,w-20,49,WS_BORDER|ES_READONLY|ES_MULTILINE|WS_VSCROLL);SendMessageW(value,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);
        if(row.end){GuidedSshText exception("Нет значения · "+row.type);if(!show_guided_snmp_result_text(value,ctx,exception.value))return y+99;}else if(!show_guided_snmp_result_text(value,ctx,row.value))return y+99;y+=99;
    }
    if(ctx->page)button("Назад",0,y,half,32,[this,ctx]{if(guided_snmp_current(ctx)){--ctx->page;build();}});
    if(ctx->page+1<pages)button("Далее",half+8,y,half,32,[this,ctx,pages]{if(guided_snmp_current(ctx)&&ctx->page+1<pages){++ctx->page;build();}});
    return y+40;
}
