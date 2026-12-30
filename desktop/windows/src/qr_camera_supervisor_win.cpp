#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#include "contour/qr_camera_supervisor_win.hpp"
#include "contour/component_audit_win.hpp"
#include "qr_camera_host_launcher.hpp"
#include "qr_camera_host_wire.hpp"
#include "contour_qr_camera_host_pin.hpp"
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

namespace contour {
namespace {
using namespace std::chrono_literals;
using namespace qr_host_wire;
using Clock=std::chrono::steady_clock;
struct Handle{
    HANDLE h=nullptr;Handle()=default;explicit Handle(HANDLE value):h(value==INVALID_HANDLE_VALUE?nullptr:value){}
    Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;
    Handle(Handle&& o)noexcept:h(std::exchange(o.h,nullptr)){}
    Handle& operator=(Handle&& o)noexcept{if(this!=&o){reset();h=std::exchange(o.h,nullptr);}return *this;}
    ~Handle(){reset();}void reset()noexcept{if(h){CloseHandle(h);h=nullptr;}}
};
void check(bool ok){if(!ok)throw std::runtime_error("Локальный QR-модуль недоступен");}
void current(std::stop_token s){if(s.stop_requested())throw std::runtime_error("Локальный QR-модуль остановлен");}
std::uint64_t ticks(FILETIME t){return (static_cast<std::uint64_t>(t.dwHighDateTime)<<32)|t.dwLowDateTime;}
Nonce random_nonce(){Nonce n{};check(BCryptGenRandom(nullptr,n.data(),static_cast<ULONG>(n.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)>=0&&std::any_of(n.begin(),n.end(),[](Byte b){return b!=0;}));return n;}
std::wstring hex(const Nonce& n){const wchar_t* digits=L"0123456789abcdef";std::wstring s;for(auto b:n){s+=digits[b>>4];s+=digits[b&15];}return s;}
bool same_path(const std::filesystem::path& a,const std::filesystem::path& b){return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;}
std::filesystem::path expanded_local(std::filesystem::path p){
    p.make_preferred();check(p.is_absolute()&&p.root_name().wstring().size()==2&&p.root_name().wstring()[1]==L':');
    const auto drive=GetDriveTypeW(p.root_path().c_str());check(drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE);
    auto walk=p.root_path();for(const auto& part:p.relative_path()){auto s=part.wstring();check(!s.empty()&&s!=L"."&&s!=L".."&&s.find(L':')==std::wstring::npos&&s.back()!=L'.'&&s.back()!=L' ');walk/=part;auto a=GetFileAttributesW(walk.c_str());check(a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_REPARSE_POINT));}
    std::array<wchar_t,32768> full{};auto n=GetLongPathNameW(p.c_str(),full.data(),static_cast<DWORD>(full.size()));check(n&&n<full.size());auto out=std::filesystem::path(std::wstring(full.data(),n));out.make_preferred();check(out.root_name().wstring().size()==2&&same_path(out.root_path(),p.root_path()));return out;
}
bool final_path(HANDLE h,const std::filesystem::path& expected){std::array<wchar_t,32768> buffer{};auto n=GetFinalPathNameByHandleW(h,buffer.data(),static_cast<DWORD>(buffer.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);if(!n||n>=buffer.size())return false;std::wstring value(buffer.data(),n);if(value.starts_with(L"\\\\?\\"))value.erase(0,4);return value.size()>2&&value[1]==L':'&&value.find(L':',2)==std::wstring::npos&&same_path(value,expected);}
struct Pinned{
    std::filesystem::path path;std::vector<Handle> parents;Handle file;ComponentFileIdentity identity;
    Pinned(const std::filesystem::path& input,const std::string& expected,std::stop_token stop):path(expanded_local(input)){
        current(stop);auto walk=path.root_path();for(const auto& part:path.parent_path().relative_path()){walk/=part;Handle h(CreateFileW(walk.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));BY_HANDLE_FILE_INFORMATION info{};check(h.h&&GetFileInformationByHandle(h.h,&info)&&(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&final_path(h.h,walk));parents.push_back(std::move(h));}
        file=Handle(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};check(file.h&&GetFileType(file.h)==FILE_TYPE_DISK&&GetFileInformationByHandle(file.h,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))&&final_path(file.h,path));
        identity={(static_cast<std::uint64_t>(info.nFileSizeHigh)<<32)|info.nFileSizeLow,ticks(info.ftLastWriteTime),(static_cast<std::uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow,info.dwVolumeSerialNumber};
        auto audited=audit_component_file(path,expected,stop);current(stop);check(audited.state==ComponentAuditState::matched&&audited.identity&&*audited.identity==identity&&final_path(file.h,path));
    }
};
std::filesystem::path bundled_host(){std::array<wchar_t,32768> module{};auto n=GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));check(n&&n<module.size());return std::filesystem::path(std::wstring(module.data(),n)).parent_path()/L"ContourQrCameraHost.exe";}
struct PipeSecurity{
    PSECURITY_DESCRIPTOR descriptor=nullptr;SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,FALSE};
    PipeSecurity(){
        HANDLE raw=nullptr;check(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw));Handle token(raw);DWORD size=0;GetTokenInformation(token.h,TokenUser,nullptr,0,&size);check(size>=sizeof(TOKEN_USER)&&size<65536);
        std::vector<std::byte> data(size);check(GetTokenInformation(token.h,TokenUser,data.data(),size,&size));auto* user=reinterpret_cast<TOKEN_USER*>(data.data());check(IsValidSid(user->User.Sid));
        LPWSTR text=nullptr;check(ConvertSidToStringSidW(user->User.Sid,&text));struct Free{LPWSTR p;~Free(){LocalFree(p);}} free{text};
        const auto sddl=std::wstring(L"D:P(A;;GA;;;SY)(A;;GA;;;")+text+L")";
        check(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&descriptor,nullptr));attributes.lpSecurityDescriptor=descriptor;
    }
    ~PipeSecurity(){if(descriptor)LocalFree(descriptor);}
};
struct PipePair{Handle parent,child;};
PipePair pipe_pair(bool parent_writes){
    const auto name=L"\\\\.\\pipe\\ContourQr-"+hex(random_nonce());PipeSecurity security;
    PipePair p;const DWORD access=(parent_writes?PIPE_ACCESS_OUTBOUND:PIPE_ACCESS_INBOUND)|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE;
    p.parent=Handle(CreateNamedPipeW(name.c_str(),access,PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,65536,65536,0,&security.attributes));check(p.parent.h!=nullptr);
    p.child=Handle(CreateFileW(name.c_str(),parent_writes?GENERIC_READ:GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));check(p.child.h!=nullptr);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));check(event.h!=nullptr);OVERLAPPED ov{};ov.hEvent=event.h;
    if(!ConnectNamedPipe(p.parent.h,&ov)){auto code=GetLastError();if(code==ERROR_IO_PENDING){auto wait=WaitForSingleObject(event.h,1000);if(wait!=WAIT_OBJECT_0){CancelIoEx(p.parent.h,&ov);DWORD bytes=0;GetOverlappedResult(p.parent.h,&ov,&bytes,TRUE);throw std::runtime_error("QR private pipe connect timeout");}DWORD bytes=0;check(GetOverlappedResult(p.parent.h,&ov,&bytes,FALSE));}else check(code==ERROR_PIPE_CONNECTED);}
    ULONG pid=0;check(GetNamedPipeClientProcessId(p.parent.h,&pid)&&pid==GetCurrentProcessId());return p;
}
void exact_io(HANDLE pipe,bool write,std::span<Byte> bytes,Clock::time_point deadline,std::stop_token stop){
    for(size_t at=0;at<bytes.size();){current(stop);check(Clock::now()<deadline);Handle e(CreateEventW(nullptr,TRUE,FALSE,nullptr));check(e.h!=nullptr);OVERLAPPED ov{};ov.hEvent=e.h;DWORD n=0,want=static_cast<DWORD>(std::min<size_t>(bytes.size()-at,65536));
        BOOL ok=write?WriteFile(pipe,bytes.data()+at,want,&n,&ov):ReadFile(pipe,bytes.data()+at,want,&n,&ov);
        if(!ok){check(GetLastError()==ERROR_IO_PENDING);bool ready=false;
            while(!stop.stop_requested()&&Clock::now()<deadline){auto rc=WaitForSingleObject(e.h,25);if(rc==WAIT_OBJECT_0){ready=true;break;}if(rc!=WAIT_TIMEOUT)break;}
            if(!ready){CancelIoEx(pipe,&ov);GetOverlappedResult(pipe,&ov,&n,TRUE);current(stop);throw std::runtime_error("QR private pipe timeout");}
            check(GetOverlappedResult(pipe,&ov,&n,FALSE));
        }
        current(stop);check(n&&n<=want);at+=n;
    }
}
void require_eof(HANDLE pipe){
    Handle e(CreateEventW(nullptr,TRUE,FALSE,nullptr));check(e.h!=nullptr);OVERLAPPED ov{};ov.hEvent=e.h;BYTE extra=0;DWORD n=0;
    if(ReadFile(pipe,&extra,1,&n,&ov)){check(n==0);return;}auto code=GetLastError();
    if(code==ERROR_IO_PENDING){if(WaitForSingleObject(e.h,250)!=WAIT_OBJECT_0){CancelIoEx(pipe,&ov);GetOverlappedResult(pipe,&ov,&n,TRUE);throw std::runtime_error("QR private pipe did not close");}
        if(GetOverlappedResult(pipe,&ov,&n,FALSE)){check(n==0);return;}code=GetLastError();}
    check(code==ERROR_BROKEN_PIPE||code==ERROR_PIPE_NOT_CONNECTED);
}
struct AttrList{
    std::vector<std::byte> storage;LPPROC_THREAD_ATTRIBUTE_LIST list=nullptr;bool initialized=false;
    AttrList(){SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);check(bytes&&bytes<1024*1024);storage.resize(bytes);list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());check(InitializeProcThreadAttributeList(list,1,0,&bytes));initialized=true;}
    ~AttrList(){if(initialized)DeleteProcThreadAttributeList(list);}
};
struct Child{
    Handle job,process,thread,stop_event;bool assigned=false;bool finished=false,confirmed=false,forced=false;
    DWORD pid=0;std::uint64_t birth=0;bool process_exit_confirmed=false,job_query_ok=false;DWORD job_active=0,job_error=0;
    ~Child(){cleanup();}
    void cleanup()noexcept{
        if(finished)return;finished=true;if(!process.h){confirmed=true;return;}
        if(stop_event.h)SetEvent(stop_event.h);
        if(WaitForSingleObject(process.h,assigned?1000:0)!=WAIT_OBJECT_0){
            forced=true;if(assigned&&job.h)TerminateJobObject(job.h,2);else TerminateProcess(process.h,2);
            WaitForSingleObject(process.h,1500);
        }
        process_exit_confirmed=WaitForSingleObject(process.h,0)==WAIT_OBJECT_0;
        if(!process_exit_confirmed)return;
        if(!assigned){confirmed=true;return;}
        // Job accounting can lag the signalled process handle at termination.
        // Require the actual exact job to report zero active processes, with a
        // bounded wait; never accept a missing query or a nonzero count.
        const auto deadline=Clock::now()+750ms;
        do{
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};job_query_ok=QueryInformationJobObject(job.h,JobObjectBasicAccountingInformation,&info,sizeof(info),nullptr)!=FALSE;
            if(!job_query_ok){job_error=GetLastError();break;}
            job_active=info.ActiveProcesses;if(job_active==0){confirmed=true;break;}
            std::this_thread::sleep_for(20ms);
        }while(Clock::now()<deadline);
    }
    void launch(const Pinned& pin,PipePair& input,PipePair& output,std::stop_token stop){
        current(stop);stop_event=Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr));job=Handle(CreateJobObjectW(nullptr,nullptr));check(job.h&&stop_event.h);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_ACTIVE_PROCESS;limits.BasicLimitInformation.ActiveProcessLimit=1;check(SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)));
        AttrList attrs;HANDLE allowed[]={input.child.h,output.child.h,stop_event.h};struct InheritScope{HANDLE* handles;~InheritScope(){for(unsigned i=0;i<3;++i)if(handles[i])SetHandleInformation(handles[i],HANDLE_FLAG_INHERIT,0);}} inheritable{allowed};for(auto h:allowed)check(SetHandleInformation(h,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT));check(UpdateProcThreadAttribute(attrs.list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,allowed,sizeof(allowed),nullptr,nullptr));
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs.list;
        std::wstring command=L"\""+pin.path.wstring()+L"\" --contour-qr-private-v1";for(auto h:allowed)command+=L" "+std::to_wstring(reinterpret_cast<std::uintptr_t>(h));
        PROCESS_INFORMATION pi{};current(stop);check(CreateProcessW(pin.path.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_SUSPENDED|CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,pin.path.parent_path().c_str(),&si.StartupInfo,&pi));
        process=Handle(pi.hProcess);thread=Handle(pi.hThread);pid=pi.dwProcessId;
        std::array<wchar_t,32768> actual{};DWORD chars=static_cast<DWORD>(actual.size());check(GetProcessId(process.h)==pid&&QueryFullProcessImageNameW(process.h,0,actual.data(),&chars)&&chars&&chars<actual.size());const auto image=expanded_local(std::filesystem::path(std::wstring(actual.data(),chars)));check(same_path(image,pin.path)&&component_file_identity(image)==std::optional<ComponentFileIdentity>(pin.identity));
        FILETIME created{},ended{},kernel{},user{};check(GetProcessTimes(process.h,&created,&ended,&kernel,&user));birth=ticks(created);
        check(AssignProcessToJobObject(job.h,process.h));assigned=true;BOOL owned=FALSE;check(IsProcessInJob(process.h,job.h,&owned)&&owned);
        for(auto h:allowed)check(SetHandleInformation(h,HANDLE_FLAG_INHERIT,0));input.child.reset();output.child.reset();allowed[0]=allowed[1]=nullptr;current(stop);check(ResumeThread(thread.h)==1);thread.reset();
    }
};
struct PendingResult{QrScanResult value;~PendingResult(){clear_qr_result(value);}};
struct DeviceId{std::wstring text;explicit DeviceId(std::wstring_view value):text(value){}DeviceId(const DeviceId&)=delete;DeviceId(DeviceId&&)noexcept=default;~DeviceId(){wipe_qr_device_text(text);}};
}
struct QrHostSession::State{
    mutable std::mutex mutex;std::stop_source stop;QrHostSnapshot status;
    std::optional<QrCameraFrame> preview;std::vector<QrCameraDevice> devices;QrScanResult result;
    ~State(){clear_qr_result(result);}
    void clear()noexcept{preview.reset();devices.clear();clear_qr_result(result);}
};
namespace {
void run(const std::shared_ptr<QrHostSession::State>& state,std::filesystem::path host,std::string expected,bool listing,DeviceId id)noexcept{
    const auto token=state->stop.get_token();Child child;PendingResult pending;std::vector<QrCameraDevice> devices;QrHostPhase terminal=QrHostPhase::failed;bool clean_protocol=false;std::uint32_t failure_stage=1;
    try{
        current(token);auto request=qr_host_wire::request(listing?Kind::list:Kind::scan,id.text);wipe_qr_device_text(id.text);PipePair input,output;
        {Pinned pin(host,expected,token);input=pipe_pair(true);output=pipe_pair(false);child.launch(pin,input,output,token);}
        {std::lock_guard lock(state->mutex);current(token);state->status.phase=listing?QrHostPhase::listing:QrHostPhase::capturing;state->status.owned_pid=child.pid;state->status.owned_birth=child.birth;}
        failure_stage=2;const auto deadline=Clock::now()+(listing?15s:75s);auto nonce=random_nonce();auto h=header(listing?Kind::list:Kind::scan,request.v.size(),1,nonce);
        exact_io(input.parent.h,true,h,deadline,token);exact_io(input.parent.h,true,request.v,deadline,token);request.wipe();input.parent.reset();
        std::uint32_t sequence=0;bool got_list=false,got_result=false,done=false;
        while(!done){failure_stage=3;current(token);std::array<Byte,header_size> raw{};exact_io(output.parent.h,false,raw,deadline,token);auto packet=parse_header(raw);check(packet.nonce==nonce&&packet.sequence==++sequence&&sequence<=400);
            // Reject impossible packet lengths/types before allocating any payload.
            check((packet.kind==Kind::preview&&!listing&&!got_result&&packet.size>=9&&packet.size<=8+1280*720)||(packet.kind==Kind::devices&&listing&&!got_list&&packet.size>=4)||(packet.kind==Kind::result&&!listing&&!got_result&&packet.size>=14&&packet.size<=12+32+max_text)||(packet.kind==Kind::done&&packet.size==4));
            failure_stage=4;Bytes body;body.v.resize(packet.size);exact_io(output.parent.h,false,body.v,deadline,token);current(token);
            failure_stage=5;switch(packet.kind){
            case Kind::preview:{auto frame=parse_frame(body.v);std::lock_guard lock(state->mutex);current(token);state->preview=std::move(frame);break;}
            case Kind::devices:devices=parse_devices(body.v);got_list=true;break;
            case Kind::result:{pending.value=parse_result(body.v);got_result=true;std::lock_guard lock(state->mutex);current(token);state->status.awaiting_completion=true;break;}
            case Kind::done:{auto value=parse_done(body.v);done=true;
                if(value==Done::ok){check(listing?(got_list&&!devices.empty()):got_result);terminal=QrHostPhase::completed;}
                else if(value==Done::empty){check(listing?(got_list&&devices.empty()):!got_result);terminal=QrHostPhase::empty;}
                else{check(!got_result);terminal=value==Done::cancelled?QrHostPhase::cancelled:value==Done::unavailable?QrHostPhase::unavailable:QrHostPhase::failed;}break;}
            default:throw std::runtime_error("QR private packet rejected");
            }
        }
        failure_stage=6;for(auto until=Clock::now()+1500ms;WaitForSingleObject(child.process.h,0)!=WAIT_OBJECT_0;){current(token);check(Clock::now()<until);std::this_thread::sleep_for(25ms);}
        failure_stage=7;DWORD code=0;check(GetExitCodeProcess(child.process.h,&code)&&code==0);require_eof(output.parent.h);
        current(token);clean_protocol=true;failure_stage=0;
    }catch(...){terminal=token.stop_requested()?QrHostPhase::cancelled:QrHostPhase::failed;}
    child.cleanup();
    try{std::lock_guard lock(state->mutex);state->clear();state->status.owned_pid=child.pid;state->status.owned_birth=child.birth;state->status.cleanup_confirmed=child.confirmed;state->status.forced=child.forced;state->status.process_exit_confirmed=child.process_exit_confirmed;state->status.job_query_ok=child.job_query_ok;state->status.job_active=child.job_active;state->status.job_error=child.job_error;state->status.failure_stage=failure_stage;state->status.finished=true;state->status.awaiting_completion=false;
        if(!child.confirmed)state->status.phase=QrHostPhase::failed;
        else if(token.stop_requested())state->status.phase=QrHostPhase::cancelled;
        else if(!clean_protocol||child.forced)state->status.phase=QrHostPhase::failed;
        else{state->status.phase=terminal;if(terminal==QrHostPhase::completed){state->devices=std::move(devices);state->result=std::move(pending.value);}}
    }catch(...){}
}
}
QrHostSession QrHostLauncher::start(const std::filesystem::path& host,const std::string& expected,bool list,const std::wstring& id){
    (void)qr_host_wire::request(list?Kind::list:Kind::scan,id);auto state=std::make_shared<QrHostSession::State>();
    std::thread([state,host,expected,list,id=DeviceId(id)]()mutable{run(state,std::move(host),std::move(expected),list,std::move(id));}).detach();return QrHostSession(std::move(state));
}
QrHostSession QrHostSession::enumerate(){return QrHostLauncher::start(bundled_host(),CONTOUR_QR_CAMERA_HOST_SHA,true,{});}
QrHostSession QrHostSession::scan(const std::wstring& id){return QrHostLauncher::start(bundled_host(),CONTOUR_QR_CAMERA_HOST_SHA,false,id);}
QrHostSession::QrHostSession(QrHostSession&& o)noexcept:state_(std::move(o.state_)){}
QrHostSession& QrHostSession::operator=(QrHostSession&& o)noexcept{if(this!=&o){cancel();state_=std::move(o.state_);}return *this;}
QrHostSession::~QrHostSession(){cancel();}
QrHostSnapshot QrHostSession::snapshot()const{if(!state_)return {QrHostPhase::failed,true,true,false};std::lock_guard lock(state_->mutex);return state_->status;}
void QrHostSession::cancel()noexcept{if(!state_)return;state_->stop.request_stop();try{std::lock_guard lock(state_->mutex);state_->clear();state_->status.awaiting_completion=false;if(!state_->status.finished)state_->status.phase=QrHostPhase::stopping;}catch(...){}}
std::optional<QrCameraFrame> QrHostSession::take_preview(){if(!state_)return {};std::lock_guard lock(state_->mutex);if(state_->stop.stop_requested()||state_->status.finished)return {};auto out=std::move(state_->preview);state_->preview.reset();return out;}
std::vector<QrCameraDevice> QrHostSession::take_devices(){if(!state_)return {};std::lock_guard lock(state_->mutex);if(state_->stop.stop_requested()||!state_->status.finished||state_->status.phase!=QrHostPhase::completed)return {};return std::exchange(state_->devices,{});}
QrScanResult QrHostSession::take_result(){if(!state_)return {};std::lock_guard lock(state_->mutex);if(state_->stop.stop_requested()||!state_->status.finished||state_->status.phase!=QrHostPhase::completed)return {};return std::exchange(state_->result,{});}
}
