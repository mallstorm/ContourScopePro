// Selected RTSP declaration only. UI owns immutable context; native worker sees
// only its private exact lease, weak atomic ticket and one-shot credentials.
bool guided_camera_view(){return root==1&&state().page=="camera-live";}
bool guided_camera_current(const std::shared_ptr<GuidedCamera>& ctx){
    if(!ctx||ctx!=guided_camera||!guided_camera_view()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||!ctx->ticket.valid(GetTickCount64())||!network_ui_fresh()||(route_busy()&&route_phase!=RouteHostPhase::ready)||(ctx->lease&&ctx->lease->revoked()))return false;
    if(!camera_live_native_current(ctx->ticket.authenticated(),bool(ctx->client),bool(ctx->lease),ctx->lease&&ctx->lease->revoked(),ctx->native_generation!=0))return false;
    auto owner=ctx->owner;if(ctx->ticket.authenticated())owner.expires_ms=(std::numeric_limits<std::uint64_t>::max)();
    return guided_scope_matches(owner,network_scope_ui)&&ctx->ticket.valid(GetTickCount64());
}
bool guided_camera_cleanup_ready(){
    if(!guided_camera_cleanup.joinable())return true;
    if(WaitForSingleObject(guided_camera_cleanup.native_handle(),0)!=WAIT_OBJECT_0)return false;
    guided_camera_cleanup.join();return true;
}
void reap_guided_camera(const std::shared_ptr<GuidedCamera>& ctx){
    if(!ctx||!ctx->client||!guided_camera_cleanup_ready())return;
    try{
        guided_camera_cleanup=std::jthread([client=ctx->client]()mutable{client->stop();client.reset();});
        ctx->client.reset();
    }catch(...){/* retain exact owner; retry rather than joining native codec on UI */}
}
static void clear_guided_camera_edit(HWND edit){
    if(edit&&IsWindow(edit)){SetWindowTextW(edit,L"");SendMessageW(edit,EM_EMPTYUNDOBUFFER,0,0);}
}
static constexpr std::array<int,3> guided_camera_edits{26152,26156,26157};
bool guided_camera_surface_matches(HWND surface,const std::shared_ptr<GuidedCamera>& ctx){
    return surface&&surface==live_camera_surface&&IsWindow(surface)&&ctx&&ctx==guided_camera&&live_camera_surface_owner.lock()==ctx&&ctx->native_generation!=0;
}
static bool clear_guided_camera_surface(HWND surface){
    if(!surface||!IsWindow(surface))return false;
    RECT bounds{};if(!GetClientRect(surface,&bounds))return false;HDC dc=GetDC(surface);if(!dc)return false;
    const bool cleared=FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)))!=0;ReleaseDC(surface,dc);return cleared;
}
void destroy_guided_camera_surface(){
    const HWND old=live_camera_surface;live_camera_visible=false;live_camera_surface=nullptr;live_camera_surface_owner.reset();
    if(old&&IsWindow(old)){clear_guided_camera_surface(old);InvalidateRect(old,nullptr,FALSE);UpdateWindow(old);ShowWindow(old,SW_HIDE);DestroyWindow(old);}
}
void revoke_guided_camera(){
    auto ctx=guided_camera;if(!ctx)return;
    const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    // This lease is created here exclusively for this context; never a
    // borrowed lease from another client. Revoke before any UI/codec cleanup.
    if(ctx->lease)ctx->lease->revoke();
    if(ctx->client)ctx->client->request_stop();
    destroy_guided_camera_surface();
    if(fresh&&rendered_root==1&&rendered_page=="camera-live"){
        for(auto control:widgets)if(IsWindow(control)&&GetParent(control)==viewport){
            clear_guided_camera_edit(control);actions.erase(GetDlgCtrlID(control));EnableWindow(control,FALSE);
        }
        if(guided_camera_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }
    reap_guided_camera(ctx);
    if(ctx->client||!guided_camera_cleanup_ready())SetTimer(hwnd,live_camera_timer,150,nullptr);
}
void guard_guided_camera(){
    auto ctx=guided_camera;if(!ctx)return;
    if(guided_camera_current(ctx))return;
    revoke_guided_camera();
    if(!guided_camera_view()&&!ctx->client&&guided_camera_cleanup_ready())guided_camera.reset();
}
bool guided_camera_can_enter_manual(){
    auto ctx=guided_camera;if(ctx){revoke_guided_camera();if(ctx->client)return false;}
    return guided_camera_cleanup_ready();
}
struct GuidedCameraDraft {std::shared_ptr<GuidedCamera> owner;std::array<GuidedSshWide,3> fields;};
bool guided_camera_preserve(const std::shared_ptr<GuidedCamera>& ctx){
    return ctx&&ctx==guided_camera&&guided_camera_current(ctx)&&ctx->ticket.can_probe(GetTickCount64())&&!ctx->consent_pending;
}
void capture_guided_camera_draft(GuidedCameraDraft& draft){
    if(rendered_root!=1||rendered_page!="camera-live")return;
    auto ctx=rendered_guided_camera.lock();const bool preserve=guided_camera_preserve(ctx);if(preserve)draft.owner=ctx;
    for(std::size_t i=0;i<guided_camera_edits.size();++i)if(auto field=GetDlgItem(viewport,guided_camera_edits[i])){
        if(preserve&&(i==0||ctx->mode==CameraLiveMode::digest)){
            const int n=GetWindowTextLengthW(field);const int limit=i==0?512:i==1?256:4096;
            if(n>0&&n<=limit){auto& text=draft.fields[i].value;text.resize(static_cast<std::size_t>(n)+1,0);if(GetWindowTextW(field,text.data(),n+1)!=n)wipe_live_ssh_wide(text);}
        }
        clear_guided_camera_edit(field);
    }
}
void restore_guided_camera_draft(GuidedCameraDraft& draft){
    const bool preserve=guided_camera_preserve(draft.owner);
    for(std::size_t i=0;i<guided_camera_edits.size();++i){auto& text=draft.fields[i].value;
        if(preserve&&!text.empty())if(auto field=GetDlgItem(viewport,guided_camera_edits[i])){SetWindowTextW(field,text.c_str());SendMessageW(field,EM_EMPTYUNDOBUFFER,0,0);}
        wipe_live_ssh_wide(text);
    }draft.owner.reset();
}
void open_lan_camera(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||!snapshot||!lan_rtsp_draft_allowed(declaration,host,declaration.port)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    if((camera_player&&!camera_player->poll_cleanup())||!guided_camera_can_enter_manual()){MessageBoxW(hwnd,L"Дождитесь завершения предыдущего видеосеанса.",L"RTSP",MB_OK);return;}
    owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_camera=std::make_shared<GuidedCamera>(*owner,declaration.port);push("camera-live");
}
void select_guided_camera_mode(const std::shared_ptr<GuidedCamera>& ctx,CameraLiveMode mode){
    if(!guided_camera_preserve(ctx))return;
    for(int id:{26156,26157})clear_guided_camera_edit(GetDlgItem(viewport,id));
    ctx->mode=mode;build();
}
struct GuidedCameraCredentials{std::string user,password;~GuidedCameraCredentials(){wipe_live_ssh_text(user);wipe_live_ssh_text(password);}};
std::string take_guided_camera_edit(int id,int limit){
    auto field=GetDlgItem(viewport,id);if(!field)throw std::runtime_error("Поле RTSP недоступно");
    const int n=GetWindowTextLengthW(field);if(n<0||n>limit){clear_guided_camera_edit(field);throw std::invalid_argument("Поле RTSP превышает предел");}
    GuidedSshWide text;text.value.resize(static_cast<std::size_t>(n)+1,0);
    if(GetWindowTextW(field,text.value.data(),n+1)!=n){clear_guided_camera_edit(field);throw std::runtime_error("Поле RTSP изменилось");}
    clear_guided_camera_edit(field);text.value.resize(static_cast<std::size_t>(n));return utf8(text.value);
}
void start_guided_camera(const std::shared_ptr<GuidedCamera>& ctx){
    if(!guided_camera_preserve(ctx)||!wifi_idle()||!guided_camera_cleanup_ready()||(camera_player&&!camera_player->poll_cleanup()))return;
    const auto mode=ctx->mode;
    // A reentrant modal may navigate, hide, resize or invalidate the exact
    // ticket. Draft data is consumed and cleared before opening confirmation.
    ctx->consent_pending=true;
    struct ConsentGuard{App* app;std::shared_ptr<GuidedCamera> ctx;~ConsentGuard(){
        ctx->consent_pending=false;
        if(app->guided_camera==ctx&&app->rendered_guided_camera.lock()==ctx&&app->rendered_root==1&&app->rendered_page=="camera-live"){
            for(int id:App::guided_camera_edits)App::clear_guided_camera_edit(GetDlgItem(app->viewport,id));
            if(!ctx->client&&app->guided_camera_view())PostMessageW(app->hwnd,lan_service_refresh_message,0,0);
        }
    }} consent{this,ctx};
    GuidedSshText path(take_guided_camera_edit(26152,512));auto credentials=std::make_shared<GuidedCameraCredentials>();
    if(mode==CameraLiveMode::digest){credentials->user=take_guided_camera_edit(26156,256);credentials->password=take_guided_camera_edit(26157,4096);}
    if(!rtsp::scoped_path(path.value)||!camera_live_credentials_valid(mode,credentials->user,credentials->password))throw std::invalid_argument("Укажите точный путь RTSP /… и выберите способ входа.");
    if(MessageBoxW(hwnd,wide("Запустить выбранный поток "+ctx->owner.target+":"+std::to_string(ctx->port)+" по введённому пути? RTSP/TCP не шифрует видео и Digest не подтверждает личность сервера. Только доверенная локальная сеть, H.264 без звука и записи.").c_str(),L"RTSP · локальный просмотр",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
    if(!guided_camera_current(ctx)||!ctx->ticket.can_probe(GetTickCount64())||!wifi_idle()||ctx->mode!=mode||!guided_camera_cleanup_ready()||(camera_player&&!camera_player->poll_cleanup()))return;
    // No different draft can inherit the confirmed operation.
    for(int id:guided_camera_edits)if(auto c=GetDlgItem(viewport,id))if(GetWindowTextLengthW(c)!=0)return;
    if(!ctx->ticket.begin_auth(GetTickCount64()))return;
    const std::weak_ptr<GuidedCamera> weak=ctx;
    try{
        ctx->lease=RawStreamScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak]{auto owner=weak.lock();return owner&&owner->ticket.valid(GetTickCount64());});
        ctx->client=std::make_shared<NativeCameraPlayer>();
        std::function<RtspCredentials()> provider;if(mode==CameraLiveMode::digest)provider=[credentials]{RtspCredentials result{credentials->user,credentials->password};wipe_live_ssh_text(credentials->user);wipe_live_ssh_text(credentials->password);return result;};
        rtsp::Uri uri{ctx->owner.target,std::move(path.value),ctx->port};
        ctx->client->start_scoped(std::move(uri),ctx->lease,mode==CameraLiveMode::digest?RtspScopedAuth::digest:RtspScopedAuth::none,std::move(provider));
        ctx->native_generation=ctx->client->state().generation;
        if(!ctx->native_generation||!SetTimer(hwnd,live_camera_timer,120,nullptr))throw std::runtime_error("Локальный таймер недоступен");
        build();
    }catch(...){revoke_guided_camera();throw;}
}
static LRESULT CALLBACK live_camera_proc(HWND surface,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
    auto* app=reinterpret_cast<App*>(data);
    if(msg==WM_NCDESTROY){if(app&&app->live_camera_surface==surface){app->live_camera_surface=nullptr;app->live_camera_surface_owner.reset();app->live_camera_visible=false;}RemoveWindowSubclass(surface,live_camera_proc,74);return DefSubclassProc(surface,msg,wp,lp);}
    if(msg==WM_ERASEBKGND){RECT bounds{};GetClientRect(surface,&bounds);FillRect(reinterpret_cast<HDC>(wp),&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));return 1;}
    if(msg!=WM_PAINT)return DefSubclassProc(surface,msg,wp,lp);
    PAINTSTRUCT paint{};HDC dc=BeginPaint(surface,&paint);RECT bounds{};GetClientRect(surface,&bounds);FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    try{if(app&&app->live_camera_visible&&IsWindowVisible(surface)){
        auto ctx=app->live_camera_surface_owner.lock();
        if(app->guided_camera_surface_matches(surface,ctx)&&app->guided_camera_current(ctx)&&ctx->ticket.authenticated()&&ctx->client&&ctx->lease&&!ctx->lease->revoked()){
            auto client=ctx->client;auto lease=ctx->lease;auto s=client->state();
            if(camera_live_paint_allowed(surface==app->live_camera_surface&&IsWindow(surface),app->live_camera_surface_owner.lock()==ctx&&app->guided_camera==ctx,app->guided_camera_current(ctx)&&app->live_camera_visible&&IsWindowVisible(surface),ctx->ticket.authenticated(),ctx->lease==lease&&ctx->client==client,lease->revoked(),s.generation==ctx->native_generation,s.phase==CameraPlayPhase::playing,bool(s.frame))){
                auto& f=*s.frame;
                if(f.width&&f.height&&f.bgra.size()==std::size_t(f.width)*f.height*4&&bounds.right>0&&bounds.bottom>0){
                    auto dw=bounds.right,dh=static_cast<LONG>(std::int64_t(dw)*f.height/f.width);if(dh>bounds.bottom){dh=bounds.bottom;dw=static_cast<LONG>(std::int64_t(dh)*f.width/f.height);}
                    if(dw>0&&dh>0){BITMAPINFO bitmap{};bitmap.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bitmap.bmiHeader.biWidth=static_cast<LONG>(f.width);bitmap.bmiHeader.biHeight=-static_cast<LONG>(f.height);bitmap.bmiHeader.biPlanes=1;bitmap.bmiHeader.biBitCount=32;bitmap.bmiHeader.biCompression=BI_RGB;
                        SetStretchBltMode(dc,COLORONCOLOR);const auto painted=StretchDIBits(dc,(bounds.right-dw)/2,(bounds.bottom-dh)/2,dw,dh,0,0,f.width,f.height,f.bgra.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
                        // Atomic owner revoke may happen during the actual
                        // GDI blit. Re-read state and exact owner/lease once
                        // more, clear immediately before EndPaint if stale.
                        auto after=client->state();
                        if(painted==GDI_ERROR||!painted||!camera_live_paint_allowed(surface==app->live_camera_surface&&IsWindow(surface),app->live_camera_surface_owner.lock()==ctx&&app->guided_camera==ctx,app->guided_camera_current(ctx)&&app->live_camera_visible&&IsWindowVisible(surface),ctx->ticket.authenticated(),ctx->lease==lease&&ctx->client==client,lease->revoked(),after.generation==ctx->native_generation,after.phase==CameraPlayPhase::playing,bool(after.frame)))FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                    }
                }
            }
        }
    }}catch(...){FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));}
    EndPaint(surface,&paint);return 0;
}
void refresh_guided_camera(){
    auto ctx=guided_camera;
    // Capture only generic decoder-unavailable status before terminal revoke.
    if(ctx&&ctx->client){auto s=ctx->client->state();if(s.generation==ctx->native_generation&&s.unavailable)ctx->note="Нативный H.264 decoder Windows недоступен.";}
    guard_guided_camera();ctx=guided_camera;
    if(!ctx||!guided_camera_current(ctx)||!ctx->client){
        if((!ctx||!ctx->client)&&guided_camera_cleanup_ready()){
            KillTimer(hwnd,live_camera_timer);
            // Only the ordinary video start can be temporarily held by
            // pending teardown. Reenable actual control after cleanup; no
            // unrelated page rebuild or automatic camera action.
            if(camera_onvif_visible())if(auto start=GetDlgItem(viewport,4566))EnableWindow(start,!camera_busy&&(!camera_player||camera_player->poll_cleanup()));
        }
        return;
    }
    auto s=ctx->client->state();
    if(!guided_camera_current(ctx)||s.generation!=ctx->native_generation||s.phase==CameraPlayPhase::failed||s.phase==CameraPlayPhase::off){revoke_guided_camera();return;}
    if(s.phase==CameraPlayPhase::playing&&s.frame&&!ctx->ticket.authenticated()){if(!ctx->ticket.finish_auth(GetTickCount64())){revoke_guided_camera();return;}build();return;}
    if(auto status=GetDlgItem(viewport,26160)){SetWindowTextW(status,wide(s.note).c_str());InvalidateRect(status,nullptr,FALSE);}
    if(live_camera_visible&&guided_camera_surface_matches(live_camera_surface,ctx))InvalidateRect(live_camera_surface,nullptr,FALSE);
}
float guided_camera_screen(float w){
    auto ctx=guided_camera;float y=8;label("RTSP · выбранная локальная камера",0,y,w,32,18,true);y+=36;
    if(!guided_camera_current(ctx)){label(ctx&&!ctx->note.empty()?ctx->note:"Локальный контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического входа нет.",0,y,w,66,14,false,false,palette.muted);y+=72;button("Моя сеть",0,y,w,38,[this]{revoke_guided_camera();push("tool:devices");},true);return y+46;}
    auto field=[&](int id,const std::string& text,float x,float yy,float width,DWORD flags,int limit){auto c=widget(L"EDIT",text,id,x,yy,width,36,WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL|flags);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,limit,0);return c;};
    field(26150,ctx->owner.target,0,y,w-100,ES_READONLY,15);field(26151,std::to_string(ctx->port),w-92,y,92,ES_READONLY,5);y+=44;
    label("Только H.264 видео · RTSP/TCP без шифрования и проверки личности сервера. Без звука и записи.",0,y,w,58,14,true,false,palette.muted);y+=64;
    if(ctx->client){
        button("Остановить просмотр",0,y,w,36,[this,ctx]{if(ctx==guided_camera){revoke_guided_camera();build();}},true,nullptr,26159);y+=42;
        auto s=ctx->client->state();auto status=label(s.note,0,y,w,45,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,26160);y+=50;
        if(!ctx->ticket.authenticated())return y+8;
        if(live_camera_surface&&!guided_camera_surface_matches(live_camera_surface,ctx))destroy_guided_camera_surface();
        if(!live_camera_surface){
            live_camera_surface=CreateWindowExW(0,L"STATIC",L"Локальное видео H.264 · только просмотр",WS_CHILD,0,0,1,1,viewport,reinterpret_cast<HMENU>(26161),instance,nullptr);live_camera_surface_owner=ctx;
            if(!live_camera_surface||!SetWindowSubclass(live_camera_surface,live_camera_proc,74,reinterpret_cast<DWORD_PTR>(this))||!clear_guided_camera_surface(live_camera_surface)){revoke_guided_camera();throw std::runtime_error("Окно просмотра недоступно");}
            InvalidateRect(live_camera_surface,nullptr,FALSE);
        }
        live_camera_visible=true;live_camera_y=y;live_camera_h=std::clamp(w*9/16,180.f,360.f);return y+live_camera_h+18;
    }
    label("Точный путь потока (не полный адрес)",0,y,w,25,13,true);y+=29;
    field(26152,"",0,y,w,0,512);y+=44;
    label("Выберите способ входа",0,y,w,25,13,true);y+=29;auto half=(w-8)/2;
    button("Без входа",0,y,half,35,[this,ctx]{select_guided_camera_mode(ctx,CameraLiveMode::none);},ctx->mode==CameraLiveMode::none,nullptr,26154);
    button("Digest",half+8,y,half,35,[this,ctx]{select_guided_camera_mode(ctx,CameraLiveMode::digest);},ctx->mode==CameraLiveMode::digest,nullptr,26155);y+=42;
    if(ctx->mode==CameraLiveMode::digest){label("Имя пользователя",0,y,half,24,12);label("Пароль",half+8,y,half,24,12);y+=26;field(26156,"",0,y,half,0,256);field(26157,"",half+8,y,half,ES_PASSWORD,4096);y+=44;}
    auto start=button("Смотреть видео",0,y,w,40,[this,ctx]{start_guided_camera(ctx);},true,nullptr,26158);EnableWindow(start,ctx->mode!=CameraLiveMode::unspecified&&!ctx->consent_pending&&wifi_idle()&&guided_camera_cleanup_ready());y+=48;
    label("Путь и данные входа очищаются при попытке запуска; ничего не сохраняется. Объявление RTSP не подтверждает доступность камеры.",0,y,w,58,12,false,false,palette.muted);return y+64;
}
