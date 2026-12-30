#include "contour/protected_settings.hpp"
#include <windows.h>
#include <dpapi.h>
#include <algorithm>
#include <stdexcept>

namespace contour {
namespace {
constexpr std::size_t max_payload=1024*1024;
struct Blob {
    DATA_BLOB data{};
    ~Blob(){if(data.pbData){SecureZeroMemory(data.pbData,data.cbData);LocalFree(data.pbData);}}
};
struct ClearString { std::string value; ~ClearString(){if(!value.empty())SecureZeroMemory(value.data(),value.size());} };
[[noreturn]] void damaged(){throw std::runtime_error("Не удалось открыть защищённые профили. Проверьте учётную запись Windows; данные не изменены.");}
std::string to_hex(const DATA_BLOB& b){
    constexpr char hex[]="0123456789abcdef";std::string s;s.reserve(static_cast<std::size_t>(b.cbData)*2);
    for(DWORD i=0;i<b.cbData;i++){auto x=b.pbData[i];s+=hex[x>>4];s+=hex[x&15];}return s;
}
std::vector<BYTE> from_hex(const std::string& s){
    if(s.empty()||s.size()%2||s.size()>4*max_payload)damaged();
    auto digit=[](char c)->unsigned{if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;damaged();};
    std::vector<BYTE> b;b.reserve(s.size()/2);for(std::size_t i=0;i<s.size();i+=2)b.push_back(static_cast<BYTE>((digit(s[i])<<4)|digit(s[i+1])));return b;
}
}
Json decrypt_protected_json(const std::string& encrypted){
    auto bytes=from_hex(encrypted);DATA_BLOB input{static_cast<DWORD>(bytes.size()),bytes.data()};Blob clear;
    if(!CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&clear.data)||clear.data.cbData>max_payload)damaged();
    try{ClearString plain{{reinterpret_cast<const char*>(clear.data.pbData),clear.data.cbData}};return Json::parse(plain.value);}catch(...){damaged();}
}
std::string encrypt_protected_json(const Json& value){
    ClearString plain{value.dump()};if(plain.value.size()>max_payload)throw std::runtime_error("Защищённое хранилище переполнено");
    DATA_BLOB input{static_cast<DWORD>(plain.value.size()),reinterpret_cast<BYTE*>(plain.value.data())};Blob encrypted;
    if(!CryptProtectData(&input,L"Contour Scope Pro protected settings",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted.data))throw std::runtime_error("Windows не смогла защитить настройки");
    return to_hex(encrypted.data);
}
Json read_protected_setting(const Store& store,const std::string& key){auto encrypted=store.get(key);if(encrypted.empty())return Json::array();return decrypt_protected_json(encrypted);}
void write_protected_setting(Store& store,const std::string& key,const Json& value){if(store.readonly())throw std::runtime_error("Хранилище доступно только для чтения");store.set(key,encrypt_protected_json(value));}
}
