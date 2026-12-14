#pragma once
#include <windows.h>
#include <filesystem>
namespace contour {
int run_ui(HINSTANCE instance,int show,const std::filesystem::path& data_directory);
LRESULT automation_object(HWND hwnd,WPARAM wparam,LPARAM lparam);
void automation_focus(HWND hwnd);
}
