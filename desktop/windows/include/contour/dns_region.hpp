#pragma once
#include "contour/subscription.hpp"
#include <string>
#include <string_view>
#include <vector>
#include <set>
namespace contour {
enum class DnsRegionKind { unknown, declared, anycast, by_ip };
struct DnsRegion {
    DnsRegionKind kind=DnsRegionKind::unknown;
    std::string key="Не определён", label="Не определён", detail="Нет проверяемых сведений о регионе DNS-сервера";
};
inline DnsRegion declared_dns_region(std::string_view id,std::string_view host){
    using K=DnsRegionKind;
    if(id=="dns-ai"&&host=="dns.dns-ai.ru")return {K::declared,"RU осн.","RU · осн. заявл.","DNS-AI сообщает, что адрес ведёт на несколько равноправных серверов, а статистика относится к основным резолверам в России. Не гарантия каждого endpoint или физической локации. Источник: https://dns-ai.ru/status (29.12.2026)."};
    if(id=="geohide-eu"&&host=="eu.geohide.ru")return {K::declared,"EU","EU · заявл.","Регион EU заявлен GeoHide, не подтверждённая страна сервера. Источник: https://status.dns.geohide.ru/ru (проверено 29.12.2026)."};
    if(id=="geohide-us"&&host=="us.geohide.ru")return {K::declared,"US","US · заявл.","Регион US заявлен GeoHide, не измеренное местоположение DNS. Источник: https://status.dns.geohide.ru/ru (проверено 29.12.2026)."};
    if(id=="malw-link-cloudflare"&&host=="5u35p8m9i7.cloudflare-gateway.com")return {K::anycast,"Anycast","Глобал. / Anycast","Cloudflare Gateway использует глобальный DNS Anycast, не фиксированную страну. Источник: https://developers.cloudflare.com/reference-architecture/diagrams/sase/gateway-dns-for-isp/ (29.12.2026)."};
    if(id=="magicdns-ru"&&host=="ru.magicdns.ru")return {K::declared,"RU-релей","RU-релей · заявл.","Заявленный резервный RU-релей MagicDNS, не гарантированная локация конечного резолвера. Источник: https://magicdns.ru/ (29.12.2026)."};
    if((id=="magicdns"&&host=="dns.magicdns.ru")||(id=="magicdns-alt"&&host=="api.magicinfo.art"))return {K::declared,"DE + FI","DE + FI · заявл.","MagicDNS заявляет узлы DE и FI для этого адреса; текущий узел не измерен. Источник: https://magicdns.ru/ (29.12.2026)."};
    return {};
}
inline DnsRegion local_dns_peer_region(const std::vector<std::pair<std::string,std::string>>& peers,const std::string& observed){
    std::set<std::string> countries,addresses;
    for(const auto& [ip,country]:peers){
        if(!(public_source_ipv4(ip)||public_source_ipv6(ip))||country.size()!=2||country=="ZZ"||country[0]<'A'||country[0]>'Z'||country[1]<'A'||country[1]>'Z')return {};
        addresses.insert(ip);countries.insert(country);
    }
    if(addresses.empty()||countries.size()!=1)return {};
    std::string detail="DB-IP City (локальная база), страна по IP фактического HTTPS-соединения с DoH: ";
    bool first=true;for(const auto& ip:addresses){if(!first)detail+="; ";first=false;detail+=ip;}detail+=" · наблюдение "+observed+". Не физическое местоположение и не выход сервиса; возможен Anycast.";
    const auto country=*countries.begin();return {DnsRegionKind::by_ip,country+" по IP",country+" · по IP",std::move(detail)};
}
}
