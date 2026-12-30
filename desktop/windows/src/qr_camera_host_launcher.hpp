#pragma once
#include "contour/qr_camera_supervisor_win.hpp"
#include <filesystem>
namespace contour {
// Internal launcher path/hash parameters are used by the production pinned caller
// and the separately linked owned fixture. No arbitrary path in the UI API.
struct QrHostLauncher{
    static QrHostSession start(const std::filesystem::path&,const std::string& expected,bool list,const std::wstring& id);
};
}
