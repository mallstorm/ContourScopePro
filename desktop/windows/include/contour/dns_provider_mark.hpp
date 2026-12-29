#pragma once
#include <string_view>
namespace contour {
enum class DnsProviderMark : unsigned { unknown, ai, geohide, comss, xbox, malw, bezmezhau, geodema, webshift, magic, dagami };
constexpr DnsProviderMark dns_provider_mark(std::string_view id) noexcept {
    using M=DnsProviderMark;
    if(id=="dns-ai")return M::ai;
    if(id=="geohide-eu"||id=="geohide-us"||id=="geohide")return M::geohide;
    if(id=="comss-one"||id=="comss.one")return M::comss;
    if(id=="xbox-dns")return M::xbox;
    if(id=="malw-link"||id=="malw-link-cloudflare")return M::malw;
    if(id=="bezmezhau")return M::bezmezhau;
    if(id=="geodema")return M::geodema;
    if(id=="webshift")return M::webshift;
    if(id=="magicdns"||id=="magicdns-ru"||id=="magicdns-alt")return M::magic;
    if(id=="dagami"||id=="dagami-test")return M::dagami;
    return M::unknown;
}
}
