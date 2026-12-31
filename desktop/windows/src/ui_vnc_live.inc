// Included in App. UI owns all context fields except the atomic ticket and
// dirty notification; the native worker sees only weak ticket/dirty closures.
bool guided_vnc_view(){return root==1&&state().page=="vnc-live";}
bool guided_vnc_current(const std::shared_ptr<GuidedVnc>& ctx){
    if(!ctx||ctx!=guided_vnc||!guided_vnc_view()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||!ctx->ticket.valid(GetTickCount64())||!network_ui_fresh()||(route_busy()&&route_phase!=RouteHostPhase::ready)||(ctx->lease&&ctx->lease->revoked()))return false;
    auto owner=ctx->owner;if(ctx->ticket.authenticated())owner.expires_ms=(std::numeric_limits<std::uint64_t>::max)();
    return guided_scope_matches(owner,network_scope_ui)&&ctx->ticket.valid(GetTickCount64());
}
bool guided_vnc_cleanup_ready(){
    if(!guided_vnc_cleanup.joinable())return true;
    if(!guided_vnc_cleanup_done.load())return false;
    guided_vnc_cleanup.join();return true;
}
void reap_guided_vnc(const std::shared_ptr<GuidedVnc>& ctx){
    if(!ctx||!ctx->client||!guided_vnc_cleanup_ready())return;
    guided_vnc_cleanup_done=false;
    try{
        guided_vnc_cleanup=std::jthread([client=ctx->client,done=&guided_vnc_cleanup_done]()mutable{client->stop();client.reset();done->store(true);});
        ctx->client.reset();
    }catch(...){guided_vnc_cleanup_done=true;} // retain ownership and retry, never block UI
}
bool guided_vnc_surface_matches(HWND surface,const std::shared_ptr<GuidedVnc>& ctx){
    return surface&&surface==live_vnc_surface&&IsWindow(surface)&&ctx&&ctx==guided_vnc&&live_vnc_surface_owner.lock()==ctx;
}
static bool clear_guided_vnc_surface(HWND surface){
    if(!surface||!IsWindow(surface))return false;
    RECT bounds{};if(!GetClientRect(surface,&bounds))return false;HDC dc=GetDC(surface);
    if(!dc)return false;
    const bool cleared=FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)))!=0;ReleaseDC(surface,dc);return cleared;
}
void destroy_guided_vnc_surface(){
    // Clear the generation before any synchronous paint/destroy callbacks.
    const HWND old=live_vnc_surface;live_vnc_visible=false;live_vnc_surface=nullptr;live_vnc_surface_owner.reset();
    if(old&&IsWindow(old)){
        clear_guided_vnc_surface(old);InvalidateRect(old,nullptr,FALSE);UpdateWindow(old);
        ShowWindow(old,SW_HIDE);DestroyWindow(old);
    }
}
void revoke_guided_vnc(){
    auto ctx=guided_vnc;if(!ctx)return;
    const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    if(ctx->lease)ctx->lease->revoke();
    if(ctx->client)ctx->client->request_stop_scoped();
    destroy_guided_vnc_surface();
    if(fresh&&rendered_root==1&&rendered_page=="vnc-live"){
        for(auto control:widgets)if(IsWindow(control)&&GetParent(control)==viewport){SetWindowTextW(control,L"");actions.erase(GetDlgCtrlID(control));EnableWindow(control,FALSE);}
        if(guided_vnc_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }
    reap_guided_vnc(ctx);
    if(ctx->client||!guided_vnc_cleanup_ready())SetTimer(hwnd,live_vnc_timer,150,nullptr);
}
void guard_guided_vnc(){
    auto ctx=guided_vnc;if(!ctx)return;
    if(guided_vnc_current(ctx))return;
    revoke_guided_vnc();
    if(!guided_vnc_view()&&!ctx->client&&guided_vnc_cleanup_ready())guided_vnc.reset();
}
bool guided_vnc_can_enter_manual(){
    auto ctx=guided_vnc;if(!ctx)return guided_vnc_cleanup_ready();
    revoke_guided_vnc();return !ctx->client&&guided_vnc_cleanup_ready();
}
struct GuidedVncDraft {std::shared_ptr<GuidedVnc> owner;GuidedSshWide password;};
void capture_guided_vnc_draft(GuidedVncDraft& draft){
    if(rendered_root!=1||rendered_page!="vnc-live")return;
    if(auto field=GetDlgItem(viewport,26087)){
        auto ctx=rendered_guided_vnc.lock();
        if(ctx&&ctx==guided_vnc&&guided_vnc_current(ctx)&&ctx->ticket.can_probe(GetTickCount64())&&ctx->mode==RfbLiveMode::classic){
            const int n=GetWindowTextLengthW(field);if(n>0&&n<=8){draft.owner=ctx;draft.password.value.resize(n+1);if(GetWindowTextW(field,draft.password.value.data(),n+1)!=n)wipe_live_ssh_wide(draft.password.value);}
        }SetWindowTextW(field,L"");
    }
}
void restore_guided_vnc_draft(GuidedVncDraft& draft){
    auto ctx=draft.owner;if(ctx&&ctx==guided_vnc&&guided_vnc_current(ctx)&&ctx->ticket.can_probe(GetTickCount64())&&ctx->mode==RfbLiveMode::classic&&!draft.password.value.empty())if(auto field=GetDlgItem(viewport,26087))SetWindowTextW(field,draft.password.value.c_str());
    wipe_live_ssh_wide(draft.password.value);draft.owner.reset();
}
void open_lan_vnc(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||!snapshot||!lan_vnc_draft_allowed(declaration,host,declaration.port)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    if(vnc){const auto phase=vnc->state().phase;if(phase==RfbPhase::ready||phase==RfbPhase::connecting)return;}
    if(!guided_vnc_can_enter_manual()){MessageBoxW(hwnd,L"Дождитесь освобождения предыдущего локального VNC-сеанса.",L"VNC",MB_OK);return;}
    owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_vnc=std::make_shared<GuidedVnc>(*owner,declaration.port);push("vnc-live");
}
void select_guided_vnc_mode(const std::shared_ptr<GuidedVnc>& ctx,RfbLiveMode mode){
    if(!guided_vnc_current(ctx)||!ctx->ticket.can_probe(GetTickCount64()))return;
    if(auto field=GetDlgItem(viewport,26087))SetWindowTextW(field,L"");
    ctx->mode=mode;build();
}
void connect_guided_vnc(const std::shared_ptr<GuidedVnc>& ctx){
    if(!guided_vnc_current(ctx)||!ctx->ticket.can_probe(GetTickCount64())||!wifi_idle()||!guided_vnc_cleanup_ready())return;
    const auto mode=ctx->mode;
    auto password=std::make_shared<GuidedSshText>(mode==RfbLiveMode::classic?take_gateway_input(26087):std::string{});
    if(!rfb_live_credentials_valid(mode,password->value))throw std::invalid_argument("Выберите способ входа; классический пароль — 1–8 ASCII.");
    if(MessageBoxW(hwnd,wide("Подключиться только для просмотра к "+ctx->owner.target+":"+std::to_string(ctx->port)+"? VNC не шифрует экран и вход, не подтверждает личность сервера. Только доверенная локальная сеть.").c_str(),L"VNC · локальное устройство",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
    if(!guided_vnc_current(ctx)||!ctx->ticket.can_probe(GetTickCount64())||!wifi_idle()||ctx->mode!=mode||!guided_vnc_cleanup_ready())return;
    if(!ctx->ticket.begin_auth(GetTickCount64()))return;
    const std::weak_ptr<GuidedVnc> weak=ctx;
    try{
        ctx->lease=RfbScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak]{auto owner=weak.lock();return owner&&owner->ticket.valid(GetTickCount64());});
        ctx->client=std::make_shared<NativeRfb>();
        std::function<std::string()> provider;if(mode==RfbLiveMode::classic)provider=[password]{std::string value=password->value;wipe_live_ssh_text(password->value);return value;};
        ctx->client->start_scoped(ctx->lease,mode==RfbLiveMode::classic?RfbAuthMode::classic_password:RfbAuthMode::none,std::move(provider),[weak]{if(auto owner=weak.lock())owner->dirty.store(true);});
        if(!SetTimer(hwnd,live_vnc_timer,150,nullptr))throw std::runtime_error("Локальный таймер недоступен");build();
    }catch(...){revoke_guided_vnc();throw;}
}
static LRESULT CALLBACK live_vnc_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
    auto* app=reinterpret_cast<App*>(data);
    if(msg==WM_NCDESTROY){
        if(app&&app->live_vnc_surface==surface){app->live_vnc_surface=nullptr;app->live_vnc_surface_owner.reset();app->live_vnc_visible=false;}
        RemoveWindowSubclass(surface,live_vnc_proc,73);return DefSubclassProc(surface,msg,wp,lp);
    }
    if(msg==WM_ERASEBKGND){RECT bounds{};GetClientRect(surface,&bounds);FillRect(reinterpret_cast<HDC>(wp),&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));return 1;}
    if(msg!=WM_PAINT)return DefSubclassProc(surface,msg,wp,lp);
    PAINTSTRUCT paint{};HDC dc=BeginPaint(surface,&paint);RECT bounds{};GetClientRect(surface,&bounds);FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    // No retained frame and no input handling. Check exact visible owner before
    // and after the native read. A concurrent already-issued paint cannot be
    // retroactively revoked; the next paint/hide clears the surface.
    try{if(app&&app->live_vnc_visible&&IsWindowVisible(surface)){
        auto ctx=app->live_vnc_surface_owner.lock();
        if(app->guided_vnc_surface_matches(surface,ctx)&&app->guided_vnc_current(ctx)&&ctx->ticket.authenticated()&&ctx->client&&ctx->lease&&!ctx->lease->revoked()){
            auto s=ctx->client->state();
            if(rfb_live_paint_allowed(surface==app->live_vnc_surface&&IsWindow(surface),app->live_vnc_surface_owner.lock()==ctx&&app->guided_vnc==ctx,app->guided_vnc_current(ctx)&&app->live_vnc_visible&&IsWindowVisible(surface),ctx->ticket.authenticated(),bool(ctx->lease),ctx->lease->revoked(),s.phase==RfbPhase::ready,bool(s.frame),s.control)){
                auto rect=vnc_rect(surface,*s.frame);BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bitmap.bmiHeader.biWidth=s.frame->width;bitmap.bmiHeader.biHeight=-static_cast<LONG>(s.frame->height);bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
                SetStretchBltMode(dc,COLORONCOLOR);StretchDIBits(dc,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,0,0,s.frame->width,s.frame->height,s.frame->bgra.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
            }
        }
    }
    }catch(...){FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));}
    EndPaint(surface,&paint);return 0;
}
void refresh_guided_vnc(){
    guard_guided_vnc();auto ctx=guided_vnc;
    if(!ctx||!guided_vnc_current(ctx)||!ctx->client){if((!ctx||!ctx->client)&&guided_vnc_cleanup_ready())KillTimer(hwnd,live_vnc_timer);return;}
    auto s=ctx->client->state();if(!guided_vnc_current(ctx)||s.phase==RfbPhase::off||s.phase==RfbPhase::error||s.control){revoke_guided_vnc();return;}
    if(s.phase==RfbPhase::ready&&!ctx->ticket.authenticated()){if(!ctx->ticket.finish_auth(GetTickCount64())){revoke_guided_vnc();return;}build();return;}
    if(ctx->dirty.exchange(false)&&live_vnc_visible&&guided_vnc_surface_matches(live_vnc_surface,ctx))InvalidateRect(live_vnc_surface,nullptr,FALSE);
}
float guided_vnc_screen(float w){
    auto ctx=guided_vnc;float y=8;label("VNC · выбранное локальное устройство",0,y,w,32,18,true);y+=36;
    if(!guided_vnc_current(ctx)){label("Контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического входа нет.",0,y,w,66,14,false,false,palette.muted);y+=72;button("Моя сеть",0,y,w,38,[this]{revoke_guided_vnc();push("tool:devices");},true);return y+46;}
    auto field=[&](int id,const std::string& text,float x,float yy,float width,DWORD flags){auto c=widget(L"EDIT",text,id,x,yy,width,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|flags);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);return c;};
    field(26083,ctx->owner.target,0,y,w-100,ES_READONLY);field(26084,std::to_string(ctx->port),w-92,y,92,ES_READONLY);y+=44;
    label("Только просмотр · без шифрования и проверки личности сервера. Только доверенная локальная сеть.",0,y,w,58,14,true,false,palette.muted);y+=64;
    if(ctx->client){
        button("Остановить локальный просмотр",0,y,w,36,[this,ctx]{if(ctx==guided_vnc){revoke_guided_vnc();build();}},true,nullptr,26089);y+=42;
        if(!ctx->ticket.authenticated()){label("Подключение через точный физический интерфейс…",0,y,w,32,13);return y+38;}
        label("Локальный сеанс · только просмотр, без управления",0,y,w,32,13);y+=36;
        if(live_vnc_surface&&!guided_vnc_surface_matches(live_vnc_surface,ctx))destroy_guided_vnc_surface();
        if(!live_vnc_surface){
            // A new exact generation gets a new HWND, never another scope's
            // retained backing surface. Allocate hidden and clear it before show.
            live_vnc_surface=CreateWindowExW(0,L"STATIC",L"Локальный экран VNC · только просмотр",WS_CHILD,0,0,1,1,viewport,reinterpret_cast<HMENU>(26090),instance,nullptr);live_vnc_surface_owner=ctx;
            if(!live_vnc_surface||!SetWindowSubclass(live_vnc_surface,live_vnc_proc,73,reinterpret_cast<DWORD_PTR>(this))){revoke_guided_vnc();throw std::runtime_error("Окно просмотра недоступно");}
            if(!clear_guided_vnc_surface(live_vnc_surface)){revoke_guided_vnc();throw std::runtime_error("Не удалось очистить окно просмотра");}
            InvalidateRect(live_vnc_surface,nullptr,FALSE);
        }
        live_vnc_visible=true;live_vnc_y=y;live_vnc_h=std::clamp(w*9/16,180.f,360.f);return y+live_vnc_h+18;
    }
    label("Выберите способ входа (без автоматического выбора).",0,y,w,34,13);y+=38;const auto half=(w-8)/2;
    button("Без пароля",0,y,half,34,[this,ctx]{select_guided_vnc_mode(ctx,RfbLiveMode::none);},ctx->mode==RfbLiveMode::none,nullptr,26085);
    button("Классический пароль",half+8,y,half,34,[this,ctx]{select_guided_vnc_mode(ctx,RfbLiveMode::classic);},ctx->mode==RfbLiveMode::classic,nullptr,26086);y+=40;
    if(ctx->mode==RfbLiveMode::classic){auto pwd=field(26087,"",0,y,w,ES_PASSWORD);SendMessageW(pwd,EM_SETLIMITTEXT,8,0);SendMessageW(pwd,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"Пароль 1–8 ASCII (не сохраняется)"));y+=42;}
    auto connect=button("Подключиться для просмотра",0,y,w,38,[this,ctx]{connect_guided_vnc(ctx);},true,nullptr,26088);EnableWindow(connect,ctx->mode!=RfbLiveMode::unspecified&&wifi_idle()&&guided_vnc_cleanup_ready());y+=44;
    label("Пароль очищается при выборе режима и попытке входа. Удалённый ввод недоступен.",0,y,w,50,12,false,false,palette.muted);return y+58;
}
