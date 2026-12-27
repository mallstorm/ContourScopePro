#pragma once
#include <windows.h>
namespace contour {
inline UINT window_dpi_compatible(HWND hwnd) noexcept {
    // GetDpiForWindow exists on Windows 10/Server 2016+, not older desktop OSes.
    using GetDpiForWindowFn=UINT(WINAPI*)(HWND);
    static const auto query=reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow"));
    if(query&&hwnd){auto dpi=query(hwnd);if(dpi)return dpi;}
    HDC dc=GetDC(hwnd);if(!dc)return 96;
    auto dpi=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(hwnd,dc);
    return dpi>0?static_cast<UINT>(dpi):96u;
}
}
