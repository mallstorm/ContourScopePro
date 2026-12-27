#include "contour/workflow.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>
namespace contour {
namespace {
bool ascii_host(const std::string& host){
    if(host.empty()||host.size()>253)return false;
    auto remaining=std::string_view(host);
    while(!remaining.empty()){
        const auto stop=remaining.find('.');
        const auto label=remaining.substr(0,stop);
        if(label.empty()||label.size()>63||label.front()=='-'||label.back()=='-')return false;
        if(!std::all_of(label.begin(),label.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-';}))return false;
        if(stop==std::string_view::npos)return true;
        remaining.remove_prefix(stop+1);
    }
    return false;
}
}
QuickTarget parse_quick_target(const std::string& input) {
    auto value=trim(input);
    if(value.empty())throw std::invalid_argument("Введите адрес сайта или IP-сеть.");
    if(value.size()>4096 || std::any_of(value.begin(),value.end(),[](unsigned char c){return c<=32||c==127||c=='\\';}))
        throw std::invalid_argument("Адрес слишком длинный или содержит пробелы.");
    const auto scheme_idx=value.find("://");
    if(scheme_idx!=std::string::npos){
        auto scheme=value.substr(0,scheme_idx);
        std::transform(scheme.begin(),scheme.end(),scheme.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(scheme=="http"||scheme=="https"){
            const auto url=Url::parse(value);
            if(url.host.find(':')==std::string::npos&&!ascii_host(url.host))
                throw std::invalid_argument("Некорректное имя сайта.");
            return {QuickKind::http,url.string()};
        }
        // Never return the profile payload for display, storage, or logging.
        return {QuickKind::profile,{}};
    }
    const auto first_end=value.find_first_of("/?#");
    const auto hostpart=value.substr(0,first_end);
    const auto host_colon=std::count(hostpart.begin(),hostpart.end(),':');
    if(host_colon>=2 && !hostpart.starts_with("[")){(void)Subnet6::parse(value);return {QuickKind::network,value};}
    if(value.starts_with("[")&&value.ends_with("]")){
        auto bare=value.substr(1,value.size()-2);(void)Subnet6::parse(bare);return {QuickKind::network,bare};
    }
    const bool bare_ipv4=host_colon==0&&!hostpart.empty()&&
        std::all_of(hostpart.begin(),hostpart.end(),[](char c){return (c>='0'&&c<='9')||c=='.';});
    if(bare_ipv4&&(first_end==std::string::npos||value[first_end]=='/')){
        (void)Subnet4::parse(value);return {QuickKind::network,value};
    }
    auto url=Url::parse("https://"+value);
    if(url.host.find(':')==std::string::npos&&(!ascii_host(url.host)||(url.host.find('.')==std::string::npos&&url.host!="localhost")))
        throw std::invalid_argument("Введите домен, URL или IP-сеть.");
    return {QuickKind::http,url.string()};
}
bool task_has_problem(const Report& r) {
    if(r.state==TaskState::failed||r.state==TaskState::interrupted)return true;
    if(r.state!=TaskState::completed)return false;
    return r.result!="success"&&r.result!="calculated"&&r.result!="passive_snapshot"&&
           r.result!="media_observation"&&r.result!="imported_history";
}
std::string task_result_title(const Report& r) {
    switch(r.state) {
    case TaskState::queued:return "Ожидает запуска";
    case TaskState::running:return "Проверка идёт";
    case TaskState::cancelled:return "Остановлено";
    case TaskState::interrupted:return "Проверка прервана";
    case TaskState::failed:return "Проверка не завершена";
    case TaskState::completed:break;
    }
    if(r.result=="success")return "Проверка пройдена";
    if(r.result=="lookup_success")return "Сведения получены";
    if(r.result=="local_address")return "Локальный или специальный адрес";
    if(r.result=="lan_scan")return "Поиск LAN завершён";
    if(r.result=="partial_scan")return "Частичный поиск LAN";
    if(r.result=="port_scan")return "Проверка портов завершена";
    if(r.result=="router_read")return "Снимок роутера получен";
    if(r.result=="router_partial")return "Частичный снимок роутера";
    if(r.result=="router_compare")return "Сравнение снимков готово";
    if(r.result=="exposure_current_network")return "Текущая сеть · внешний доступ не подтверждён";
    if(r.result=="seo_crawl")return "SEO-аудит завершён";
    if(r.result=="seo_crawl_limited")return "SEO-аудит с ограничением";
    if(r.result=="metrics_observed")return "Метрики получены";
    if(r.result=="metrics_no_data")return "Нет данных за период";
    if(r.result=="speed_observed")return "Скорость измерена";
    if(r.result=="speed_partial")return "Частичный замер скорости";
    if(r.result=="access_denied")return "Сайт ответил: доступ ограничен";
    if(r.result=="rate_limited")return "Сайт ответил: лимит запросов";
    if(r.result=="not_found")return "Сайт ответил: страница не найдена";
    if(r.result=="unexpected_code"||r.result=="marker_not_found"||r.result=="no_content")return "Ответ есть, условие не выполнено";
    if(r.result=="passive_snapshot")return "Сведения о сети получены";
    if(r.result=="calculated")return "Расчёт готов";
    if(r.result=="onvif_ok")return "ONVIF: ответ камеры подтверждён";
    if(r.result=="onvif_failed")return "ONVIF: ответ не подтверждён";
    if(r.result=="onvif_cancelled")return "ONVIF: отменено";
    if(r.result=="dlna_ok")return "UPnP/DLNA: получен ответ устройства";
    if(r.result=="dlna_failed")return "UPnP/DLNA: не подтверждено";
    if(r.result=="dlna_cancelled")return "UPnP/DLNA: отменено";
    if(r.result=="ftp_ok")return "FTP/FTPS: сервер подтвердил ответ";
    if(r.result=="ftp_failed")return "FTP/FTPS: операция не подтверждена";
    if(r.result=="ftp_cancelled")return "FTP/FTPS: отменено";
    if(r.result=="ssh_ok")return "SSH/SFTP: получен ответ сервера";
    if(r.result=="ssh_failed")return "SSH/SFTP: операция не подтверждена";
    if(r.result=="ssh_cancelled")return "SSH/SFTP: отменено";
    if(r.result=="snmp_read")return "SNMP: чтение подтверждено";
    if(r.result=="snmp_partial")return "SNMP: неполный обход";
    if(r.result=="snmp_failed")return "SNMP: данные не получены";
    if(r.result=="dav_ok")return "WebDAV: сервер подтвердил операцию";
    if(r.result=="dav_failed")return "WebDAV: операция не подтверждена";
    if(r.result=="dav_cancelled")return "WebDAV: отменено";
    if(r.result=="wifi_scan")return "Свежее сканирование Wi-Fi";
    if(r.result=="wifi_cache")return "Кеш Wi-Fi получен";
    if(r.result=="wifi_meter")return "Сигнал измерен";
    if(r.result=="wifi_denied")return "Windows не разрешает доступ к Wi-Fi";
    if(r.result=="wifi_unavailable")return "Данные Wi-Fi недоступны";
    if(r.result=="wifi_cancelled")return "Замер отменён";
    if(r.result=="multicast_ts")return "Медиапакеты IPTV подтверждены";
    if(r.result=="multicast_datagrams")return "Получены UDP-пакеты";
    if(r.result=="multicast_no_data")return "Медиаданные не наблюдались";
    if(r.result=="record_saved")return "Запись сохранена";
    if(r.result=="record_stopped")return "Запись остановлена";
    if(r.result=="record_partial")return "Неполная запись сохранена";
    if(r.result=="record_failed")return "Запись не состоялась";
    if(r.result=="stream_sample")return "Медиавыборка подтверждена";
    if(r.result=="stream_manifest")return "Манифест получен";
    if(r.result=="stream_encrypted")return "Защищённый поток";
    if(r.result=="stream_denied")return "Поток требует доступ";
    if(r.result=="media_observation")return "Состояние плеера сохранено";
    if(r.result=="imported_history")return "Импортированная запись";
    if(r.result=="no_http")return "HTTP-ответ не подтверждён";
    return task_has_problem(r)?"Проверка выявила отклонение":"Завершено";
}
std::string fact_title(const Fact& f) {
    if(f.stage=="DNS")return "Разрешение адреса";
    if(f.stage=="TCP")return "Соединение";
    if(f.stage=="TLS")return "Шифрование";
    if(f.stage=="TLS/HTTP")return "Отправка HTTPS / TLS";
    if(f.stage=="Ping")return "Пинг";
    if(f.stage=="Trace")return "Трассировка";
    if(f.stage=="Body")return "Чтение ответа";
    if(f.stage=="Assessment")return "Заключение";
    if(f.stage=="DNS Reference")return "Сравнение с DoH";
    if(f.stage=="RDAP source")return "Региональный реестр";
    if(f.stage=="RDAP range")return "Диапазон регистрации";
    if(f.stage=="RDAP name")return "Название регистрации";
    if(f.stage=="RDAP country")return "Страна регистрации";
    if(f.stage=="RDAP handle")return "Идентификатор";
    if(f.stage=="RDAP type")return "Тип записи";
    if(f.stage=="RDAP status")return "Статус записи";
    if(f.stage=="BGP prefix")return "Префикс BGP";
    if(f.stage=="BGP origin")return "Origin ASN (BGP)";
    if(f.stage=="External IP")return "Внешний IP";
    if(f.stage=="Lookup source")return "Источник";
    if(f.stage=="Lookup target")return "Объект проверки";
    if(f.stage=="Lookup")return "Запрос сведений";
    if(f.stage=="Neighbor")return "Сосед LAN";
    if(f.stage=="LAN")return "Локальная сеть";
    if(f.stage=="Port")return "TCP-порт";
    if(f.stage=="HTTP")return "Ответ сайта";
    if(f.stage=="Rule")return "Условие проверки";
    if(f.stage=="Adapter")return "Сетевой интерфейс";
    if(f.stage=="WLAN")return "Wi-Fi";
    if(f.stage=="Subnet")return "Подсеть";
    return f.stage;
}
std::string fact_status(const Fact& f) {
    if(f.state=="response")return "Есть ответ";
    if(f.state=="pass"||f.state=="ok")return "Пройдено";
    if(f.state=="fail"||f.state=="error")return "Ошибка";
    if(f.state=="up")return "Активен";
    if(f.state=="down"||f.state=="disconnected")return "Не подключён";
    if(f.state=="timeout")return "Тайм-аут";
    if(f.state=="hop")return "Переход";
    if(f.state=="reached")return "Цель достигнута";
    if(f.state=="incomplete")return "Не завершено";
    if(f.state=="observed")return "Наблюдение";
    if(f.state=="answered")return "Получен адрес";
    if(f.state=="open")return "Открыт";
    if(f.state=="closed")return "Закрыт";
    if(f.state=="cancelled")return "Остановлено";
    if(f.state=="not_applicable")return "Не применяется";
    if(f.state=="snapshot")return "Сведения получены";
    if(f.state=="unavailable")return "Недоступно";
    if(f.state=="calculated")return "Рассчитано";
    return f.state;
}
}
