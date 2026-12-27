#pragma once
#include <windows.h>
#include <string>
#include <optional>
namespace contour {
struct NativeWindowsVersion {DWORD major{},minor{},build{};};
// RtlGetVersion is queried only from the already loaded system ntdll. This
// avoids manifest-sensitive GetVersionEx reporting 6.2 on newer Windows.
inline std::optional<NativeWindowsVersion> native_windows_version() noexcept {
    const auto ntdll=GetModuleHandleW(L"ntdll.dll");
    if(!ntdll)return {};
    using Query=LONG (WINAPI*)(OSVERSIONINFOW*);
    const auto query=reinterpret_cast<Query>(GetProcAddress(ntdll,"RtlGetVersion"));
    if(!query)return {};
    OSVERSIONINFOW value{};value.dwOSVersionInfoSize=sizeof(value);
    if(query(&value)<0||!value.dwMajorVersion)return {};
    return NativeWindowsVersion{value.dwMajorVersion,value.dwMinorVersion,value.dwBuildNumber};
}
// Current pinned Go cores (Xray/sing-box) have no support for pre-Win10 OS.
// Unknown version does not fabricate an incompatibility; launch still verifies
// binaries and reports the real native result. Newer Windows is not guaranteed.
inline bool native_modern_core_known_unsupported(const std::optional<NativeWindowsVersion>& version) noexcept {
    return version&&version->major>0&&version->major<10;
}
inline std::string native_modern_core_error(const std::optional<NativeWindowsVersion>& version) {
    if(!native_modern_core_known_unsupported(version))return {};
    return "Xray/sing-box: требуется Windows 10 / Server 2016 или новее. Обнаружена Windows "+
        std::to_string(version->major)+"."+std::to_string(version->minor)+
        ". Локальный DPI можно проверить отдельно; системный туннель недоступен.";
}
}
