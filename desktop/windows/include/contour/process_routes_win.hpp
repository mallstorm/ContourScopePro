#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace contour {
struct RunningExecutable {std::string name,path;unsigned instances=0;};
// Resolves a real, local, 32/64-bit Win32 image to the canonical DOS path used by process rules.
std::string canonical_executable(const std::filesystem::path& path);
std::vector<RunningExecutable> running_executables();
struct InstalledBrowser {std::string name,path,source;};
 // Read-only discovery from native browser registrations, App Paths, known install roots and running Win32 browsers.
std::vector<InstalledBrowser> installed_browsers();
 // Isolated test inventory; never used by the application UI.
std::vector<InstalledBrowser> installed_browsers_fixture(const std::filesystem::path& root,const std::wstring& registry_root);
}
