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
struct ImportReceipt {std::size_t projects_added{},reports_added{},duplicates{};};
}
