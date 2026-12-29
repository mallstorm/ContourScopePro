#pragma once
#include "domain.hpp"
namespace contour {
struct ImportedProject {std::string name,source_key,payload;};
struct AndroidImportPlan {
    std::vector<ImportedProject> projects;
    std::vector<Report> reports;
    std::vector<std::string> warnings;
};
AndroidImportPlan prepare_android_import(const std::string& bytes);
AndroidImportPlan prepare_android_import(const ImportPreview& preview);
// Reapply an allow-list and redaction to metadata exported from a stored project; no raw payload forwarding.
Json sanitize_project_metadata_export(const std::string& name,const Json& imported);
struct ImportReceipt {std::size_t projects_added{},reports_added{},duplicates{};};
}
