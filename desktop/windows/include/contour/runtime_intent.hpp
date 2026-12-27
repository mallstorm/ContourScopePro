#pragma once
#include <string>
#include <stdexcept>
namespace contour {
struct RuntimeIntent {
    bool dpi=false,routing=false,restore=true;
    bool start_dpi() const noexcept {return restore&&dpi;}
    bool start_routing(bool rollback_pending) const noexcept {return restore&&routing&&!rollback_pending;}
    // Failures, shutdown and automatic dependent modules never change the last manual choice.
    void user_dpi(bool on) noexcept {dpi=on;}
    void user_routing(bool on) noexcept {routing=on;}
};
inline std::wstring quote_windows_arg(const std::wstring& text){
    std::wstring out=L"\"";std::size_t slashes=0;
    for(wchar_t c:text){
        if(c==L'\\'){++slashes;continue;}
        if(c==L'\"')out.append(slashes*2+1,L'\\');
        else out.append(slashes,L'\\');
        slashes=0;out+=c;
    }
    out.append(slashes*2,L'\\');return out+L"\"";
}
inline std::wstring startup_command(const std::wstring& exe,const std::wstring& directory){
    if(exe.empty()||directory.empty()||exe.find(L'\0')!=std::wstring::npos||directory.find(L'\0')!=std::wstring::npos)throw std::invalid_argument("Invalid startup path");
    auto command=quote_windows_arg(exe)+L" --tray --data-dir "+quote_windows_arg(directory);
    // Windows Run value is documented as a max 260-character command line.
    if(command.size()>259)throw std::invalid_argument("Portable path too long for Windows Run; use a shorter directory");
    return command;
}
}
