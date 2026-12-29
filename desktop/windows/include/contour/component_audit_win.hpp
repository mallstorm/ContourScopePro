#pragma once
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <cstdint>
namespace contour {
struct ComponentFileIdentity {std::uint64_t size{},write_ticks{},file_index{};std::uint32_t volume{};bool operator==(const ComponentFileIdentity&)const=default;};
enum class ComponentAuditState {missing,unreadable,unverified,matched,mismatch,cancelled,changed};
struct ComponentAuditReceipt {ComponentAuditState state=ComponentAuditState::unverified;std::optional<ComponentFileIdentity> identity;std::string expected_sha,observed_sha,observed_at;};
// Read-only local non-reparse path and identity, no component execution or network.
std::optional<ComponentFileIdentity> component_file_identity(const std::filesystem::path& file);
ComponentAuditReceipt audit_component_file(const std::filesystem::path& file,const std::string& expected_sha,std::stop_token stop={});
std::string component_audit_label(ComponentAuditState state);
// Project metadata export is local JSON only; protect active database and app/module paths even after user selects a save path.
bool safe_project_export_destination(const std::filesystem::path& file,const std::filesystem::path& data_directory,const std::filesystem::path& app_directory);
}
