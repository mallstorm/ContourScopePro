#pragma once
#include <windows.h>
#include <filesystem>
namespace contour {
inline constexpr UINT automation_invoke_message=WM_APP+34;
inline constexpr wchar_t automation_tag_name[]=L"Contour.Native.ActionIdentity";
int run_ui(HINSTANCE instance,int show,const std::filesystem::path& data_directory);
LRESULT automation_object(HWND hwnd,WPARAM wparam,LPARAM lparam);
void automation_focus(HWND hwnd);
}
