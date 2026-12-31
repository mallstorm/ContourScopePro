// Dedicated selected Telnet view. All App/HWND operations are UI-thread-only.
bool guided_console_view(){return root==1&&state().page=="console-live";}
bool guided_console_current(const std::shared_ptr<GuidedConsole>& ctx){
    if(!ctx||ctx!=guided_console||!guided_console_view()||!IsWindowVisible(hwnd)||IsIconic(hwnd)||!ctx->ticket.valid(GetTickCount64())||!network_ui_fresh()||(route_busy()&&route_phase!=RouteHostPhase::ready)||(ctx->lease&&ctx->lease->revoked()))return false;
    if(!console_live_native_current(ctx->ticket.authenticated(),bool(ctx->client),bool(ctx->lease),ctx->lease&&ctx->lease->revoked(),ctx->native_generation!=0))return false;
    auto owner=ctx->owner;if(ctx->ticket.authenticated())owner.expires_ms=(std::numeric_limits<std::uint64_t>::max)();
    return guided_scope_matches(owner,network_scope_ui)&&ctx->ticket.valid(GetTickCount64());
}
bool guided_console_cleanup_ready(){
    if(!guided_console_cleanup.joinable())return true;
    if(WaitForSingleObject(guided_console_cleanup.native_handle(),0)!=WAIT_OBJECT_0)return false;
    guided_console_cleanup.join();return true;
}
void reap_guided_console(const std::shared_ptr<GuidedConsole>& ctx){
    if(!ctx||!ctx->client||!guided_console_cleanup_ready())return;
    try{guided_console_cleanup=std::jthread([client=ctx->client]()mutable{client->stop();client.reset();});ctx->client.reset();}
    catch(...){/* keep exact client and retry off UI */}
}
static constexpr wchar_t guided_console_property[]=L"ContourScopedConsoleOwner";
static constexpr int guided_console_output_id=26180,guided_console_line_id=26181;
static LRESULT CALLBACK guided_console_edit_proc(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR){
    if(message==WM_NCDESTROY){RemoveWindowSubclass(window,guided_console_edit_proc,75);return DefSubclassProc(window,message,wp,lp);}
    if(message==WM_COPY||message==WM_CUT||message==WM_PASTE||message==WM_CONTEXTMENU||message==WM_UNDO||message==EM_UNDO)return 0;
    if(message==WM_KEYDOWN&&((GetKeyState(VK_CONTROL)<0&&(wp=='C'||wp=='V'||wp=='X'||wp=='Z'||wp==VK_INSERT))||(GetKeyState(VK_SHIFT)<0&&(wp==VK_INSERT||wp==VK_DELETE))))return 0;
    if(message==WM_CHAR&&(wp==3||wp==22||wp==24||wp==26))return 0;
    return DefSubclassProc(window,message,wp,lp);
}
bool guided_console_control(HWND c,int id,const std::shared_ptr<GuidedConsole>& owner){
    const bool live=c&&IsWindow(c);
    return live&&console_live_control_matches(bool(owner),live,GetParent(c)==viewport,GetDlgCtrlID(c)==id,GetPropW(c,guided_console_property)==reinterpret_cast<HANDLE>(owner.get()));
}
void clear_guided_console_controls(const std::shared_ptr<GuidedConsole>& expected={}){
    // Retain exact old rendered generation until its native controls are
    // blanked, with the registry removed before synchronous callbacks.
    auto owner=guided_console_controls_owner;if(expected&&owner!=expected)return;
    const auto output=guided_console_output,input=guided_console_input;
    guided_console_output=guided_console_input=nullptr;guided_console_controls_owner.reset();++guided_console_control_serial;
    for(auto [c,id]:{std::pair{output,guided_console_output_id},std::pair{input,guided_console_line_id}})
        if(guided_console_control(c,id,owner)){
            SetWindowTextW(c,L"");SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);
            RemovePropW(c,guided_console_property);ShowWindow(c,SW_HIDE);std::erase(widgets,c);DestroyWindow(c);
        }
}
bool tag_guided_console_control(HWND c,int id,const std::shared_ptr<GuidedConsole>& ctx){
    if(!guided_console_current(ctx)||!IsWindow(c)||GetParent(c)!=viewport||GetDlgCtrlID(c)!=id||(guided_console_controls_owner&&guided_console_controls_owner!=ctx))return false;
    if(!SetPropW(c,guided_console_property,reinterpret_cast<HANDLE>(ctx.get())))return false;
    if(!SetWindowSubclass(c,guided_console_edit_proc,75,0)){RemovePropW(c,guided_console_property);return false;}
    guided_console_controls_owner=ctx;
    if(id==guided_console_output_id)guided_console_output=c;else if(id==guided_console_line_id)guided_console_input=c;else return false;
    return true;
}
void revoke_guided_console(){
    auto ctx=guided_console;if(!ctx)return;
    const bool fresh=!ctx->ui_revoked;ctx->ticket.revoke();ctx->ui_revoked=true;
    // Private lease solely created by this UI context, never borrowed.
    if(ctx->lease)ctx->lease->revoke();
    if(ctx->client)ctx->client->request_stop(ctx->native_generation);
    clear_guided_console_controls(ctx);
    if(fresh&&((rendered_root==1&&rendered_page=="console-live")||(rebuilding&&guided_console_view()))){
        for(int id:{26176,26177,26178,26179,26182})if(auto c=GetDlgItem(viewport,id)){actions.erase(id);EnableWindow(c,FALSE);}
        if(guided_console_view()&&IsWindowVisible(hwnd)&&!IsIconic(hwnd))PostMessageW(hwnd,lan_service_refresh_message,0,0);
    }
    reap_guided_console(ctx);
    if(ctx->client||!guided_console_cleanup_ready())SetTimer(hwnd,live_console_timer,150,nullptr);
}
void guard_guided_console(){
    auto ctx=guided_console;if(!ctx||guided_console_current(ctx))return;
    revoke_guided_console();if(!guided_console_view()&&!ctx->client&&guided_console_cleanup_ready())guided_console.reset();
}
bool guided_console_can_enter_manual(){
    auto ctx=guided_console;if(ctx){revoke_guided_console();if(ctx->client)return false;}
    return guided_console_cleanup_ready();
}
bool guided_console_manual_idle(){
    if(!console)return true;auto s=console->state();wipe_live_ssh_text(s.text);return s.phase!=ConsoleState::Phase::connected&&s.phase!=ConsoleState::Phase::connecting;
}
void open_lan_console(const LanScope& scope,const std::string& fact,const std::string& stamp,const LanServiceDeclaration& declaration){
    const auto host=fact.substr(0,fact.find(" · "));auto owner=current_lan_draft(scope,host);const auto rows=current_lan_rows(scope,network_scope_ui.scopes);const auto* snapshot=current_service_snapshot(scope);
    if(!owner||owner->stamp!=stamp||selected_lan_fact!=fact||std::find(rows.neighbors.begin(),rows.neighbors.end(),fact)==rows.neighbors.end()||!wifi_idle()||!snapshot||!lan_telnet_draft_allowed(declaration,host,declaration.port)||std::find(snapshot->rows.begin(),snapshot->rows.end(),declaration)==snapshot->rows.end())return;
    if(!guided_console_manual_idle()||!guided_console_can_enter_manual()){MessageBoxW(hwnd,L"Дождитесь завершения предыдущего сеанса консоли.",L"Telnet",MB_OK);return;}
    owner->expires_ms=snapshot->observed_ms+lan_service_max_age_ms;guided_console=std::make_shared<GuidedConsole>(*owner,declaration.port);push("console-live");
}
bool guided_console_draft(const std::shared_ptr<GuidedConsole>& ctx){return guided_console_current(ctx)&&ctx->ticket.can_probe(GetTickCount64())&&!ctx->consent_pending;}
void select_guided_console_mode(const std::shared_ptr<GuidedConsole>& ctx,ConsoleLiveMode mode){if(!guided_console_draft(ctx))return;ctx->mode=mode;build();}
void start_guided_console(const std::shared_ptr<GuidedConsole>& ctx){
    if(!guided_console_draft(ctx)||ctx->mode==ConsoleLiveMode::unspecified||!wifi_idle()||!guided_console_cleanup_ready()||!guided_console_manual_idle())return;
    const auto mode=ctx->mode;ctx->consent_pending=true;
    struct Guard{App* app;std::shared_ptr<GuidedConsole> ctx;~Guard(){ctx->consent_pending=false;if(ctx==app->guided_console&&!ctx->client&&app->guided_console_view())PostMessageW(app->hwnd,lan_service_refresh_message,0,0);}} guard{this,ctx};
    auto warning=mode==ConsoleLiveMode::tls?"TLS проверяет доверенный сертификат и точный IP. Нет перехода на незашифрованный режим.":"Без шифрования и проверки личности устройства; команды и пароли могут быть перехвачены.";
    if(MessageBoxW(hwnd,wide("Открыть текстовый сеанс "+ctx->owner.target+":"+std::to_string(ctx->port)+"? "+warning+" Только доверенное локальное устройство. Автоматического входа нет.").c_str(),L"Telnet · локальный сеанс",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
    if(!guided_console_current(ctx)||!ctx->ticket.can_probe(GetTickCount64())||ctx->mode!=mode||!wifi_idle()||!guided_console_cleanup_ready()||!guided_console_manual_idle())return;
    if(!ctx->ticket.begin_auth(GetTickCount64()))return;
    const std::weak_ptr<GuidedConsole> weak=ctx;
    try{
        ctx->lease=RawStreamScopeLease::for_lan(ctx->owner.scope,ctx->owner.target,ctx->port,ctx->owner.scope_digest,ctx->owner.route_digest,[weak]{auto owner=weak.lock();return owner&&owner->ticket.valid(GetTickCount64());});
        ctx->client=std::make_shared<ScopedNativeConsole>();ctx->native_generation=ctx->client->start(ctx->owner.target,ctx->port,mode==ConsoleLiveMode::tls,ctx->lease);
        if(!ctx->native_generation||!SetTimer(hwnd,live_console_timer,150,nullptr))throw std::runtime_error("Локальный таймер недоступен");
        build();
    }catch(...){revoke_guided_console();throw;}
}
struct GuidedConsoleStateCopy{ScopedConsoleState value;~GuidedConsoleStateCopy(){wipe_live_ssh_text(value.text);}};
bool guided_console_connected(const std::shared_ptr<GuidedConsole>& ctx,const ScopedConsoleState& s){
    return guided_console_current(ctx)&&ctx->ticket.authenticated()&&ctx->client&&ctx->lease&&!ctx->lease->revoked()&&s.generation==ctx->native_generation&&s.phase==ConsoleState::Phase::connected;
}
bool clear_guided_console_input(const std::shared_ptr<GuidedConsole>& ctx){
    auto c=guided_console_input;if(guided_console_controls_owner!=ctx||!guided_console_control(c,guided_console_line_id,ctx))return false;
    const bool ok=SetWindowTextW(c,L"")!=FALSE;SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);if(!ok)revoke_guided_console();return ok;
}
void send_guided_console(const std::shared_ptr<GuidedConsole>& ctx){
    if(!guided_console_current(ctx)||!ctx->client||ctx->consent_pending||guided_console_controls_owner!=ctx||!guided_console_control(guided_console_input,guided_console_line_id,ctx))return;
    auto client=ctx->client;auto lease=ctx->lease;auto generation=ctx->native_generation;const auto control_serial=guided_console_control_serial;
    {GuidedConsoleStateCopy s{client->state()};if(!guided_console_connected(ctx,s.value)||s.value.line_pending){clear_guided_console_input(ctx);return;}}
    ctx->consent_pending=true;
    struct Guard{App* app;std::shared_ptr<GuidedConsole> ctx;~Guard(){app->clear_guided_console_input(ctx);ctx->consent_pending=false;}} guard{this,ctx};
    GuidedSshWide input;auto field=guided_console_input;int n=GetWindowTextLengthW(field);
    if(n<0||n>4096)throw std::invalid_argument("Строка превышает предел");
    input.value.resize(static_cast<std::size_t>(n)+1,0);
    if(GetWindowTextW(field,input.value.data(),n+1)!=n||!clear_guided_console_input(ctx))return;
    input.value.resize(n);GuidedSshText line(utf8(input.value));wipe_live_ssh_wide(input.value);
    {auto wire=telnet::line(line.value);if(!wire.empty())SecureZeroMemory(wire.data(),wire.size());}
    // Never echo the user's command or password in the consent caption.
    const auto approved=MessageBoxW(hwnd,wide("Передать одну введённую строку устройству "+ctx->owner.target+":"+std::to_string(ctx->port)+"? Она может выполнить действие. Ответ может содержать введённый секрет.").c_str(),L"Telnet · явная отправка",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
    if(!approved||!guided_console_current(ctx)||ctx->client!=client||ctx->lease!=lease||ctx->native_generation!=generation)return;
    GuidedConsoleStateCopy current{client->state()};
    const bool exact_control=control_serial==guided_console_control_serial&&guided_console_controls_owner==ctx&&guided_console_control(guided_console_input,guided_console_line_id,ctx);
    if(!console_live_send_allowed(guided_console_connected(ctx,current.value),ctx==guided_console,ctx->ticket.authenticated(),current.value.generation==generation,current.value.phase==ConsoleState::Phase::connected,current.value.line_pending,ctx->consent_pending,exact_control&&GetWindowTextLengthW(guided_console_input)==0))return;
    if(!client->send(generation,line.value))throw std::runtime_error("Строка не принята; проверьте состояние сеанса");
}
bool show_guided_console_output(const std::shared_ptr<GuidedConsole>& ctx,const ScopedConsoleState& state){
    try{
    auto c=guided_console_output;auto client=ctx->client;auto lease=ctx->lease;
    if(!guided_console_connected(ctx,state)||guided_console_controls_owner!=ctx||!guided_console_control(c,guided_console_output_id,ctx))return false;
    GuidedSshText crlf("");crlf.value.reserve(state.text.size()*2);for(char ch:state.text){if(ch=='\n')crlf.value+='\r';crlf.value+=ch;}
    GuidedSshWide shown;shown.value=wide(crlf.value);
    if(!guided_console_connected(ctx,state)||ctx->client!=client||ctx->lease!=lease||!guided_console_control(c,guided_console_output_id,ctx))return false;
    // Avoid resetting the user's scroll/selection for unchanged native text.
    bool same=false;const auto n=GetWindowTextLengthW(c);
    if(n>=0&&static_cast<std::size_t>(n)==shown.value.size()){
        GuidedSshWide previous;previous.value.resize(static_cast<std::size_t>(n)+1,0);
        same=GetWindowTextW(c,previous.value.data(),n+1)==n&&std::wstring_view(previous.value.data(),n)==shown.value;
    }
    if(!guided_console_connected(ctx,state)||ctx->client!=client||ctx->lease!=lease||guided_console_controls_owner!=ctx||!guided_console_control(c,guided_console_output_id,ctx))return false;
    if(!same){if(!SetWindowTextW(c,shown.value.c_str()))return false;SendMessageW(c,EM_EMPTYUNDOBUFFER,0,0);SendMessageW(c,EM_SETSEL,-1,-1);SendMessageW(c,EM_SCROLLCARET,0,0);}
    GuidedConsoleStateCopy after{client->state()};
    return guided_console_connected(ctx,after.value)&&ctx->client==client&&ctx->lease==lease&&guided_console_controls_owner==ctx&&guided_console_control(c,guided_console_output_id,ctx);
    }catch(...){return false;}
}
void refresh_guided_console(){
    try{
    guard_guided_console();auto ctx=guided_console;
    if(!ctx||!guided_console_current(ctx)||!ctx->client){
        if((!ctx||!ctx->client)&&guided_console_cleanup_ready()){KillTimer(hwnd,live_console_timer);if(root==1&&state().page=="console")if(auto c=GetDlgItem(viewport,26183))EnableWindow(c,TRUE);}
        return;
    }
    GuidedConsoleStateCopy s{ctx->client->state()};
    if(!guided_console_current(ctx)||s.value.generation!=ctx->native_generation||s.value.phase==ConsoleState::Phase::failed||s.value.phase==ConsoleState::Phase::off){revoke_guided_console();return;}
    if(s.value.phase==ConsoleState::Phase::connected&&!ctx->ticket.authenticated()){if(!ctx->ticket.finish_auth(GetTickCount64())){revoke_guided_console();return;}build();return;}
    if(auto c=GetDlgItem(viewport,26179)){SetWindowTextW(c,wide(s.value.note).c_str());InvalidateRect(c,nullptr,FALSE);}
    if(ctx->ticket.authenticated()){
        if(!show_guided_console_output(ctx,s.value)){revoke_guided_console();return;}
        if(auto c=GetDlgItem(viewport,26182))EnableWindow(c,!s.value.line_pending&&!ctx->consent_pending);
        if(guided_console_control(guided_console_input,guided_console_line_id,ctx))EnableWindow(guided_console_input,!s.value.line_pending&&!ctx->consent_pending);
    }
    }catch(...){revoke_guided_console();}
}
float guided_console_screen(float w){
    auto ctx=guided_console;float y=8;label("Telnet · выбранное локальное устройство",0,y,w,32,18,true);y+=36;
    if(!guided_console_current(ctx)){label("Локальный контекст завершён. Повторно выберите текущее устройство и сервис. Автоматического входа нет.",0,y,w,66,14,false,false,palette.muted);y+=72;button("Моя сеть",0,y,w,38,[this]{revoke_guided_console();push("tool:devices");},true);return y+46;}
    auto edit=[&](int id,const std::string& text,float x,float yy,float width,float height,DWORD style,int limit){auto c=widget(L"EDIT",text,id,x,yy,width,height,WS_TABSTOP|WS_BORDER|style);SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(input_font),TRUE);SendMessageW(c,EM_SETLIMITTEXT,limit,0);return c;};
    edit(26174,ctx->owner.target,0,y,w-100,36,ES_READONLY|ES_AUTOHSCROLL,15);edit(26175,std::to_string(ctx->port),w-92,y,92,36,ES_READONLY|ES_AUTOHSCROLL,5);y+=44;
    label("TLS проверяет сертификат и IP. Без TLS нет шифрования или подтверждения личности. Только доверенная LAN.",0,y,w,58,14,true,false,palette.muted);y+=64;
    if(!ctx->client){auto half=(w-8)/2;button("TLS",0,y,half,35,[this,ctx]{select_guided_console_mode(ctx,ConsoleLiveMode::tls);},ctx->mode==ConsoleLiveMode::tls,nullptr,26176);button("Без TLS",half+8,y,half,35,[this,ctx]{select_guided_console_mode(ctx,ConsoleLiveMode::plain);},ctx->mode==ConsoleLiveMode::plain,nullptr,26177);y+=42;auto start=button("Подключить",0,y,w,40,[this,ctx]{start_guided_console(ctx);},true,nullptr,26178);EnableWindow(start,ctx->mode!=ConsoleLiveMode::unspecified&&!ctx->consent_pending&&guided_console_cleanup_ready()&&guided_console_manual_idle());y+=48;label("Объявление Telnet не подтверждает доступность. Никаких автоматических команд или входа.",0,y,w,45,13,false,false,palette.muted);return y+50;}
    button("Отключить",0,y,w,36,[this,ctx]{if(ctx==guided_console){revoke_guided_console();build();}},true,nullptr,26178);y+=42;
    GuidedConsoleStateCopy s{ctx->client->state()};auto status=label(s.value.note,0,y,w,38,13,false,false,palette.muted);SetWindowLongPtrW(status,GWLP_ID,26179);y+=44;
    if(!ctx->ticket.authenticated())return y+8;
    auto output=edit(guided_console_output_id,"",0,y,w,180,ES_READONLY|ES_MULTILINE|WS_VSCROLL|ES_AUTOVSCROLL,131072);y+=188;
    auto command=edit(guided_console_line_id,"",0,y,w,36,ES_PASSWORD|ES_AUTOHSCROLL,4096);y+=42;
    if(!tag_guided_console_control(output,guided_console_output_id,ctx)||!tag_guided_console_control(command,guided_console_line_id,ctx)||!show_guided_console_output(ctx,s.value)){
        // Untagged new controls are empty; destroy via normal rebuild.
        revoke_guided_console();return y+8;
    }
    auto send=button("Отправить строку",0,y,w,40,[this,ctx]{send_guided_console(ctx);},true,nullptr,26182);EnableWindow(send,!s.value.line_pending&&!ctx->consent_pending);EnableWindow(command,!s.value.line_pending&&!ctx->consent_pending);y+=48;
    label("Ввод скрыт; очищается при подтверждении, отказе и перестройке окна. Ответ может повторить секрет. Без истории и копирования.",0,y,w,60,13,false,false,palette.muted);return y+66;
}
