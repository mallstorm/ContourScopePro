#include "contour/stream_probe.hpp"
#include "contour/iptv.hpp"
#include "contour/platform.hpp"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <stdexcept>
#include <random>
#include <thread>
namespace contour {
namespace {
using Clock=std::chrono::steady_clock;
struct Internet {HINTERNET h{};explicit Internet(HINTERNET v):h(v){}~Internet(){if(h)WinHttpCloseHandle(h);}Internet(const Internet&)=delete;};
struct Cancelled{};struct TransportError:std::runtime_error{using std::runtime_error::runtime_error;};struct Expired:TransportError{using TransportError::TransportError;};
std::int64_t ms(Clock::time_point t){return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-t).count();}
std::string lower(std::string s){for(auto& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}
std::string header(HINTERNET req,DWORD query){std::array<wchar_t,4097> b{};DWORD n=static_cast<DWORD>(b.size()*sizeof(wchar_t));if(!WinHttpQueryHeaders(req,query,WINHTTP_HEADER_NAME_BY_INDEX,b.data(),&n,WINHTTP_NO_HEADER_INDEX))return {};return utf8(std::wstring(b.data()));}
[[noreturn]] void fail(const char* stage){
    auto code=GetLastError();if(code==ERROR_WINHTTP_NAME_NOT_RESOLVED)throw TransportError("DNS: имя сервера не разрешено");
    if(code==ERROR_WINHTTP_SECURE_FAILURE)throw TransportError("TLS: защищённое соединение или сертификат не подтверждены");
    if(code==ERROR_WINHTTP_CANNOT_CONNECT||code==ERROR_WINHTTP_CONNECTION_ERROR)throw TransportError("TCP/HTTP: соединение не подтверждено");
    if(code==ERROR_WINHTTP_TIMEOUT)throw TransportError(std::string(stage)+": тайм-аут");
    throw TransportError(std::string(stage)+" (Windows "+std::to_string(code)+")");
}
struct Sample {Url url;int code=0;std::string mime;std::vector<unsigned char> data;std::size_t redirects=0;std::int64_t headers=0,read=0;bool complete=false,redirect_blocked=false;};
class Fetcher {
    Internet session_;
    const Url root_;
    const std::stop_token stop_;
    Clock::time_point deadline_;
public:
    Fetcher(Url root,std::stop_token stop,Clock::time_point begun,unsigned seconds=40):session_(WinHttpOpen(L"ContourScopePro/Windows stream check",WINHTTP_ACCESS_TYPE_NO_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)),root_(std::move(root)),stop_(stop),deadline_(begun+std::chrono::seconds(seconds)){
        if(!session_.h)fail("WinHTTP");if(!WinHttpSetTimeouts(session_.h,3500,3500,3500,4000))fail("Тайм-аут");
    }
    void check()const{if(stop_.stop_requested())throw Cancelled{};if(Clock::now()>=deadline_)throw Expired("Истекло заданное время потока");}
    Sample get(Url current,std::size_t limit=stream_probe_limit,std::int64_t read_limit_ms=4500,std::function<void(std::span<const unsigned char>)> consumer={}){
        check();Sample s;s.url=current;if(current.origin()!=root_.origin())throw std::runtime_error("Внешний CDN: укажите его конечную ссылку вручную");
        const auto start=Clock::now();Internet connection(WinHttpConnect(session_.h,wide(root_.host).c_str(),root_.port,0));if(!connection.h)fail("Соединение");
        for(unsigned hop=0;hop<=3;++hop){
            check();Internet req(WinHttpOpenRequest(connection.h,L"GET",wide(current.path).c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,current.secure()?WINHTTP_FLAG_SECURE:0));
            if(!req.h)fail("HTTP запрос");DWORD flags=WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION|WINHTTP_DISABLE_REDIRECTS;
            if(!WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&flags,sizeof(flags)))fail("Политика HTTP");
            if(!WinHttpSendRequest(req.h,L"Accept: */*\r\nIcy-MetaData: 0\r\nAccept-Encoding: identity\r\n",static_cast<DWORD>(-1L),WINHTTP_NO_REQUEST_DATA,0,0,0)||!WinHttpReceiveResponse(req.h,nullptr)){check();fail("HTTP/TLS");}
            check();DWORD code=0,n=sizeof(code);if(!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&code,&n,WINHTTP_NO_HEADER_INDEX))fail("Код HTTP");
            s.url=current;s.code=static_cast<int>(code);s.headers=ms(start);s.redirects=hop;
            if(code>=300&&code<400){auto next=same_origin_stream_ref(current,header(req.h,WINHTTP_QUERY_LOCATION));if(next&&hop<3&&next->string()!=current.string()){current=*next;continue;}s.redirect_blocked=true;return s;}
            auto mime=header(req.h,WINHTTP_QUERY_CONTENT_TYPE);auto semi=mime.find(';');if(semi!=std::string::npos)mime.resize(semi);
            s.mime=lower(trim(mime));if(s.mime.size()>96||std::any_of(s.mime.begin(),s.mime.end(),[](unsigned char c){return c<32||c>=127;}))s.mime.clear();
            if(code<200||code>=300||(consumer&&code!=200))return s;
            auto content_length=header(req.h,WINHTTP_QUERY_CONTENT_LENGTH);std::uint64_t known=0;bool size_known=false;
            if(!content_length.empty()){auto [p,ec]=std::from_chars(content_length.data(),content_length.data()+content_length.size(),known);size_known=ec==std::errc{}&&p==content_length.data()+content_length.size();}
            const auto read_start=Clock::now();std::array<unsigned char,16384> buffer{};if(!consumer)s.data.reserve(std::min<std::size_t>(limit,stream_probe_limit));std::size_t total=0;
            while(total<limit){
                check();if(read_limit_ms>0&&ms(read_start)>read_limit_ms)break;DWORD got=0;
                auto want=static_cast<DWORD>(std::min<std::size_t>(buffer.size(),limit-total));
                if(!WinHttpReadData(req.h,buffer.data(),want,&got)){check();if(consumer||s.data.empty())fail("Чтение потока");break;}
                if(!got){s.complete=!size_known||total==known;break;}if(size_known&&total+got>known)throw TransportError("HTTP: размер тела не совпадает");total+=got;
                if(consumer)consumer({buffer.data(),got});else s.data.insert(s.data.end(),buffer.begin(),buffer.begin()+got);
                if(size_known&&total==known){s.complete=true;break;}
            }
            s.read=std::max<std::int64_t>(1,ms(read_start));return s;
        }
        throw std::runtime_error("Перенаправление не завершилось");
    }
};
bool status(StreamProbe& r,const Sample& s){
    r.http_code=s.code;r.redirects+=s.redirects;
    if(s.redirect_blocked){r.state=StreamProbeState::denied;r.detail="Перенаправление на другой origin или слишком много перенаправлений. Введите конечную ссылку вручную.";return false;}
    if(s.code>=200&&s.code<300)return true;
    if(s.code==401||s.code==407){r.state=StreamProbeState::auth;r.detail="Нужна действующая авторизация";}
    else if(s.code==403||s.code==451||s.code==429){r.state=StreamProbeState::denied;r.detail="HTTP "+std::to_string(s.code)+": сервер ограничил доступ. Это не доказывает блокировку провайдером.";}
    else {r.state=StreamProbeState::unavailable;r.detail="Сервер ответил HTTP "+std::to_string(s.code);}
    return false;
}
bool is_hls(const Sample& s){
    std::string_view v;if(!s.data.empty())v={reinterpret_cast<const char*>(s.data.data()),std::min<std::size_t>(s.data.size(),16)};
    if(v.starts_with("\xEF\xBB\xBF"))v.remove_prefix(3);return v.starts_with("#EXTM3U")||s.mime=="application/vnd.apple.mpegurl"||s.mime=="application/x-mpegurl"||s.mime=="audio/mpegurl";
}
bool is_html(const Sample& s){if(s.mime=="text/html"||s.mime=="application/xhtml+xml")return true;std::string head; if(!s.data.empty())head=lower(trim(std::string(reinterpret_cast<const char*>(s.data.data()),std::min<std::size_t>(s.data.size(),128))));return head.starts_with("<html")||head.starts_with("<!doctype html");}
void sample_info(StreamProbe& r,const Sample& s){
    r.bytes=s.data.size();r.read_ms=s.read;r.mime=s.mime;r.speed_kbps=r.bytes>=4096&&s.read>0?r.bytes*8/static_cast<std::uint64_t>(s.read):0;
    auto kind=stream_sample_container(s.data);if(is_html(s)||kind.empty()){r.state=StreamProbeState::invalid;r.detail=s.data.empty()?"Сервер ответил, но данных нет":is_html(s)?"Сервер вернул веб-страницу, а не медиаданные":"Данные получены, но сигнатура медиаконтейнера не подтверждена";return;}
    if(r.container.empty())r.container=kind;else r.container+=" · "+kind;
    if(kind=="MPEG-TS"){auto ts=inspect_ts(s.data);if(r.video.empty())r.video=ts.video;if(r.audio.empty())r.audio=ts.audio;r.service=ts.service;
        r.steps.push_back(ts.pmt?"MPEG-TS: PAT/PMT и CRC подтверждены":"MPEG-TS: синхронизация, PAT/PMT не подтверждены по выборке");}
    r.state=StreamProbeState::sample;r.detail="Сигнатура медиаконтейнера подтверждена. Декодирование и воспроизведение не проверялись.";
    r.steps.push_back("Получено "+std::to_string(r.bytes)+" байт медиавыборки");
}
}
StreamProbe probe_stream(const Url& input,std::string route,std::stop_token stop){
    StreamProbe r;r.route=std::move(route);const auto begun=Clock::now();
    try{
        auto root=Url::parse(validate_stream_url(input.string()));Fetcher fetch(root,stop,begun);
        auto first=fetch.get(root);r.headers_ms=first.headers;r.mime=first.mime;r.steps.push_back("HTTP "+std::to_string(first.code)+" · заголовки "+std::to_string(first.headers)+" мс");
        if(!status(r,first)){}else if(is_hls(first)){
            r.container="HLS";
            if(!first.complete){r.state=StreamProbeState::manifest;r.detail="Манифест неполный (лимит/тайм-аут); сегменты не запрошены";}
            else{
                auto parse=[](const Sample& s){return parse_hls_manifest(std::string(s.data.begin(),s.data.end()));};
                auto manifest=parse(first);auto base=first.url;r.variants=manifest.variants.size();
                if(manifest.master){
                    auto best=std::max_element(manifest.variants.begin(),manifest.variants.end(),[](const auto& a,const auto& b){return a.bandwidth<b.bandwidth;});
                    r.bitrate_kbps=best->bandwidth/1000;r.resolution=best->resolution;auto [v,a]=hls_codec_names(best->codecs);r.video=v;r.audio=a;
                    r.steps.push_back("Вариантов качества "+std::to_string(r.variants)+"; выбран самый высокий заявленный битрейт для проверки");
                    if(manifest.external_audio)r.steps.push_back("Отдельная аудиодорожка заявлена, не загружалась");
                    if(manifest.encrypted){r.encrypted=true;r.state=StreamProbeState::encrypted;r.detail="Мастер-манифест объявляет защиту; ключи и сегменты не запрошены.";}
                    else if(auto next=same_origin_stream_ref(base,best->reference)){
                        auto media=fetch.get(*next);
                        if(status(r,media)){if(!media.complete){r.state=StreamProbeState::manifest;r.detail="Медиа-манифест неполный";}else{manifest=parse(media);base=media.url;if(manifest.master)throw std::invalid_argument("Вложенный мастер HLS не проверяется");r.state=StreamProbeState::unavailable;}}
                    }else{r.state=StreamProbeState::manifest;r.detail="Качество находится на внешнем CDN. Введите конечную ссылку вручную.";}
                }
                // An ordinary media manifest or successful master-to-media transition.
                if(!manifest.master&&r.state==StreamProbeState::unavailable&&r.detail.empty()){
                    r.segments=manifest.segments.size();r.live=manifest.live;r.encrypted=manifest.encrypted;
                    const HlsSegment* selected=nullptr;
                    if(manifest.live){for(auto it=manifest.segments.rbegin();it!=manifest.segments.rend();++it)if(!it->gap){selected=&*it;break;}}
                    else for(const auto& s:manifest.segments)if(!s.gap){selected=&s;break;}
                    if(!selected){r.state=StreamProbeState::manifest;r.detail=manifest.has_parts?"LL-HLS: пока только частичные сегменты":"В манифесте нет готовых сегментов";}
                    else if(selected->encrypted){r.state=StreamProbeState::encrypted;r.detail="Сегмент зашифрован. Ключи, расшифровка и медиаданные не запрашивались.";}
                    else if(selected->byte_range){r.state=StreamProbeState::manifest;r.detail="HLS с BYTERANGE: манифест доступен, выборка не запрошена.";}
                    else if(auto segment=same_origin_stream_ref(base,selected->reference)){
                        auto media=fetch.get(*segment);if(status(r,media))sample_info(r,media);
                    }else{r.state=StreamProbeState::manifest;r.detail="Сегмент находится на внешнем CDN. Автоматическая отправка запроса за пределы origin запрещена.";}
                }
            }
        }else if(is_html(first)){r.state=StreamProbeState::invalid;r.detail="HTML вместо медиапотока";}
        else{
            std::string head(first.data.begin(),first.data.begin()+std::min<std::size_t>(first.data.size(),4096));
            if(head.find("<MPD")!=std::string::npos&&(first.mime=="application/dash+xml"||trim(head).starts_with("<?xml")||trim(head).starts_with("<MPD"))){
                r.container="DASH";r.encrypted=head.find("ContentProtection")!=std::string::npos;r.state=r.encrypted?StreamProbeState::encrypted:StreamProbeState::manifest;r.detail="Манифест DASH получен; сегменты, ключи и декодирование не проверялись.";
            }else sample_info(r,first);
        }
        fetch.check();
    }catch(const Cancelled&){r.state=StreamProbeState::cancelled;r.detail="Проверка отменена";}
    catch(const TransportError& e){r.state=stop.stop_requested()?StreamProbeState::cancelled:StreamProbeState::unavailable;r.detail=stop.stop_requested()?"Проверка отменена":e.what();}
    catch(const std::exception& e){r.state=stop.stop_requested()?StreamProbeState::cancelled:StreamProbeState::invalid;r.detail=stop.stop_requested()?"Проверка отменена":e.what();}
    r.start_ms=ms(begun);r.slow=r.state==StreamProbeState::sample&&(r.start_ms>5000||(r.bitrate_kbps&&r.speed_kbps&&r.bytes>=stream_probe_limit/2&&r.speed_kbps<r.bitrate_kbps));return r;
}
namespace {
struct RecordingLimit{};
class RecordingFile {
    HANDLE handle_=INVALID_HANDLE_VALUE;
    std::filesystem::path target_,temp_;
public:
    std::uint64_t bytes=0;
    explicit RecordingFile(std::filesystem::path target):target_(std::move(target)){
        if(target_.empty()||lower(utf8(target_.extension().wstring()))!=".ts")throw std::invalid_argument("Выберите новый файл .ts");
        if(std::filesystem::exists(target_))throw std::invalid_argument("Файл уже существует. Перезапись запрещена.");
    }
    ~RecordingFile(){if(handle_!=INVALID_HANDLE_VALUE)CloseHandle(handle_);if(!temp_.empty()&&!bytes)DeleteFileW(temp_.c_str());}
    void write(std::span<const unsigned char> data){
        if(!complete_clear_ts(data))throw std::invalid_argument("Обнаружен повреждённый или защищённый MPEG-TS пакет");
        if(handle_==INVALID_HANDLE_VALUE){
            std::random_device rnd;
            for(int i=0;i<8;++i){auto candidate=target_;candidate+=L".recording-"+std::to_wstring(rnd());
                handle_=CreateFileW(candidate.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(handle_!=INVALID_HANDLE_VALUE){temp_=std::move(candidate);break;}if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)break;}
            if(handle_==INVALID_HANDLE_VALUE)throw std::runtime_error("Не удалось создать временный файл записи");
        }
        std::size_t pos=0;
        while(pos<data.size()){DWORD n=0;auto count=static_cast<DWORD>(std::min<std::size_t>(data.size()-pos,1024*1024));
            if(!WriteFile(handle_,data.data()+pos,count,&n,nullptr)||!n)throw std::runtime_error("Не удалось записать данные на диск");
            pos+=n;
        }
        bytes+=data.size();
    }
    std::filesystem::path finish(bool partial){
        if(handle_==INVALID_HANDLE_VALUE||!bytes)return {};
        LARGE_INTEGER pos{};pos.QuadPart=static_cast<LONGLONG>(bytes);
        const bool ok=SetFilePointerEx(handle_,pos,nullptr,FILE_BEGIN)&&SetEndOfFile(handle_)&&FlushFileBuffers(handle_);
        CloseHandle(handle_);handle_=INVALID_HANDLE_VALUE;
        if(!ok)throw std::runtime_error("Не удалось подтвердить целостность файла; сохранён временный файл");
        auto final=target_;if(partial){final.replace_extension(L".partial.ts");}
        if(!MoveFileExW(temp_.c_str(),final.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Не удалось опубликовать запись без перезаписи; сохранён временный файл");
        temp_.clear();return final;
    }
    const std::filesystem::path& temp()const{return temp_;}
};
void record_response(const Sample& s){if(s.redirect_blocked)throw std::runtime_error("Перенаправление вне исходного origin запрещено");if(s.code!=200)throw std::runtime_error("HTTP "+std::to_string(s.code)+": запись недоступна");}
HlsManifest record_manifest(const Sample& s){
    record_response(s);if(!s.complete||s.data.size()>stream_probe_limit)throw std::runtime_error("Неполный или слишком большой HLS манифест");
    auto m=parse_hls_manifest(std::string(s.data.begin(),s.data.end()));validate_record_manifest(m);return m;
}
}
StreamRecording record_stream(const Url& input,const std::filesystem::path& target,unsigned seconds,std::uint64_t max_bytes,std::stop_token stop){
    StreamRecording r;const auto begun=Clock::now();
    try{
        if(seconds<1||seconds>3600||max_bytes<3*ts_packet_size||max_bytes>1024ull*1024*1024)throw std::invalid_argument("Допустимо 1–3600 секунд, до 1 ГБ");
        max_bytes-=max_bytes%ts_packet_size;
        RecordingFile file(target);
        try{
            auto root=Url::parse(validate_stream_url(input.string()));Fetcher fetch(root,stop,begun,seconds);
            auto first=fetch.get(root,stream_probe_limit,4500);record_response(first);
            if(is_hls(first)){
                r.hls=true;auto manifest=record_manifest(first);auto base=first.url;
                if(manifest.master){
                    auto best=std::max_element(manifest.variants.begin(),manifest.variants.end(),[](const auto& a,const auto& b){return a.bandwidth<b.bandwidth;});
                    auto next=same_origin_stream_ref(base,best->reference);if(!next)throw std::runtime_error("Внешний HLS CDN: введите конечный адрес вручную");
                    auto media=fetch.get(*next,stream_probe_limit,0);manifest=record_manifest(media);base=media.url;
                    if(manifest.master)throw std::runtime_error("Вложенный HLS мастер не поддерживается");
                }
                auto reload=base;std::optional<std::uint64_t> next;unsigned empty_polls=0;
                double recorded_seconds=0;
                for(;;){
                    fetch.check();auto from=first_unrecorded_segment(manifest,next);
                    if(from==manifest.segments.size()){if(++empty_polls>=20&&manifest.live)throw std::runtime_error("Прямой эфир перестал обновляться");}
                    else empty_polls=0;
                    for(auto i=from;i<manifest.segments.size();++i){
                        fetch.check();const auto& seg=manifest.segments[i];
                        auto url=same_origin_stream_ref(base,seg.reference);if(!url)throw std::runtime_error("Внешний адрес сегмента HLS запрещён");
                        const auto limit=static_cast<std::size_t>(std::min<std::uint64_t>(16ull*1024*1024,max_bytes-file.bytes));
                        if(limit<ts_packet_size)throw RecordingLimit{};
                        auto payload=fetch.get(*url,limit+1,0);record_response(payload);
                        if(payload.data.size()>limit){if(limit<16ull*1024*1024)throw RecordingLimit{};throw std::runtime_error("HLS-сегмент превышает 16 МБ");}
                        if(!payload.complete||!complete_clear_ts(payload.data))throw std::runtime_error("Неполный, повреждённый или защищённый HLS-сегмент");
                        file.write(payload.data);++r.segments;recorded_seconds+=seg.duration;next=manifest.sequence+i+1;
                        if(recorded_seconds>=seconds||file.bytes>=max_bytes)throw RecordingLimit{};
                    }
                    if(!manifest.live)break;
                    for(int i=0;i<20;++i){fetch.check();std::this_thread::sleep_for(std::chrono::milliseconds(200));}
                    auto media=fetch.get(reload,stream_probe_limit,0);manifest=record_manifest(media);base=media.url;
                    if(manifest.master)throw std::runtime_error("Формат HLS изменился");
                }
            }else{
                auto aligned=first.data.size()-first.data.size()%ts_packet_size;
                if(aligned<3*ts_packet_size||!complete_clear_ts(std::span(first.data).first(aligned)))throw std::runtime_error("Разрешён только целый незашифрованный MPEG-TS");
                std::vector<unsigned char> carry;
                auto consume=[&](std::span<const unsigned char> bytes){
                    carry.insert(carry.end(),bytes.begin(),bytes.end());auto count=carry.size()-carry.size()%ts_packet_size;
                    if(count){file.write(std::span(carry).first(count));carry.erase(carry.begin(),carry.begin()+count);}
                };
                if(first.complete){
                    consume(std::span(first.data).first(static_cast<std::size_t>(std::min<std::uint64_t>(max_bytes,first.data.size()))));
                    if(file.bytes>=max_bytes)throw RecordingLimit{};
                    if(!carry.empty())throw std::runtime_error("Поток завершился посреди TS-пакета");
                }else{
                    // Re-open the chosen direct URL after format detection; current network route is retained.
                    auto body=fetch.get(first.url,static_cast<std::size_t>(max_bytes),0,consume);
                    record_response(body);
                    if(!body.complete&&file.bytes<max_bytes)throw std::runtime_error("Поток завершился раньше ожидаемого");
                    if(body.complete&&!carry.empty())throw std::runtime_error("Поток завершился посреди TS-пакета");
                }
            }
            if(!file.bytes)throw std::runtime_error("Источник не передал MPEG-TS");
            r.state=RecordingState::saved;r.detail="Записаны только полные незашифрованные MPEG-TS пакеты";
        }catch(const RecordingLimit&){r.state=file.bytes?RecordingState::saved:RecordingState::failed;r.detail=file.bytes?"Достигнут установленный предел записи":"Первый сегмент не помещается в установленный предел";}
        catch(const Expired&){r.state=file.bytes?RecordingState::saved:RecordingState::failed;r.detail=file.bytes?"Достигнута заданная длительность":"Истекло время до получения TS";}
        catch(const Cancelled&){r.state=file.bytes?RecordingState::stopped:RecordingState::failed;r.detail=file.bytes?"Запись остановлена пользователем":"Отменено до получения данных";}
        catch(const std::exception& e){r.state=file.bytes?RecordingState::partial:RecordingState::failed;r.detail=e.what();}
        r.bytes=file.bytes;
        if(r.bytes)try{r.file=file.finish(r.state==RecordingState::partial);}catch(const std::exception& e){r.state=RecordingState::partial;r.detail=e.what();r.file=file.temp();}
    }catch(const std::exception& e){r.detail=e.what();}
    r.elapsed_ms=ms(begun);return r;
}
}
