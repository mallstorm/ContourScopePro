#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include <cstdint>
#include <stop_token>
namespace contour {
struct RunningExecutable {std::string name,path;unsigned instances=0;};
// Resolves a real, local, 32/64-bit Win32 image to the canonical DOS path used by process rules.
std::string canonical_executable(const std::filesystem::path& path);
std::vector<RunningExecutable> running_executables();
// Local passive OS socket table observations, not tunnel/service attribution.
std::string app_socket_path_key(const std::string& canonical_path);
struct AppSocketRow {std::string path;std::optional<std::uint64_t> instances,tcp_established,udp_bound;};
struct AppSocketSnapshot {std::uint64_t tick=0;std::vector<AppSocketRow> rows;};
AppSocketSnapshot read_app_socket_counts(const std::vector<std::string>& canonical_paths,std::stop_token stop={});
class NativeAppSocketMonitor {
    struct Impl;std::unique_ptr<Impl> p_;
public:
    NativeAppSocketMonitor();~NativeAppSocketMonitor();
    NativeAppSocketMonitor(const NativeAppSocketMonitor&)=delete;NativeAppSocketMonitor& operator=(const NativeAppSocketMonitor&)=delete;
    void select(std::vector<std::string> paths);
    AppSocketSnapshot snapshot()const;
};
struct InstalledBrowser {std::string name,path,source;};
 // Read-only discovery from native browser registrations, App Paths, known install roots and running Win32 browsers.
std::vector<InstalledBrowser> installed_browsers();
 // Isolated test inventory; never used by the application UI.
std::vector<InstalledBrowser> installed_browsers_fixture(const std::filesystem::path& root,const std::wstring& registry_root);
}
