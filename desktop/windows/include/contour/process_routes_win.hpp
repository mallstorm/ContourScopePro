#pragma once
#include <filesystem>
#include <string>
#include <vector>
namespace contour {
struct RunningExecutable {std::string name,path;unsigned instances=0;};
// Resolves a real, local, 32/64-bit Win32 image to the canonical DOS path used by process rules.
std::string canonical_executable(const std::filesystem::path& path);
std::vector<RunningExecutable> running_executables();
}
