#pragma once
#include "domain.hpp"
#include "import.hpp"
#include <filesystem>
struct sqlite3;
namespace contour {
enum class ReportList { history, final_top };
struct StoreSummary {std::int64_t projects{},local_projects{},imported_projects{},report_rows{},root_reports{},final_reports{},batch_children{},imported_reports{},report_payload_bytes{},project_payload_bytes{};};
struct ProjectMetadata {std::int64_t id{};std::string name,origin;std::int64_t payload_bytes{};};
class Store {
    sqlite3* db_{};
    bool readonly_{};
    void exec(const char* sql);
    void save_row(Report& report);
public:
    explicit Store(const std::filesystem::path& directory,bool readonly=false,bool recover_interrupted=true);
    ~Store();
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    bool readonly()const{return readonly_;}
    void save(Report& report);
    void save_batch(Report& parent,std::vector<Report>& children);
    std::vector<Report> reports(std::size_t limit=1000,std::size_t offset=0,ReportList mode=ReportList::history)const;
    std::optional<Report> report(std::int64_t id)const;
    std::vector<Report> children(std::int64_t parent)const;
    std::int64_t add_project(const std::string& name);
    std::vector<std::pair<std::int64_t,std::string>> projects(std::size_t limit=1000,std::size_t offset=0,const std::string& search={})const;
    std::string project_origin(std::int64_t id)const;
    std::int64_t project_count(const std::string& search={})const;
    StoreSummary summary()const;
    std::optional<ProjectMetadata> project_metadata(std::int64_t id)const;
    // Metadata-only export; never returns settings, source keys, protected ledgers or raw stored payload.
    Json project_export(std::int64_t id)const;
    std::optional<std::string> project_name(std::int64_t id)const;
    std::string project_details(std::int64_t id)const;
    ImportReceipt import_android(const AndroidImportPlan& plan);
    // Dedicated durable settings transaction; does not reopen/recover running reports.
    static bool persist_route_recovery_baseline(const std::filesystem::path& directory,const std::string& receipt);
    // Exact optional value and atomic compare-and-set; missing and empty are distinct.
    std::optional<std::string> setting_value(const std::string& key)const;
    bool compare_exchange_setting(const std::string& key,const std::optional<std::string>& expected,const std::string& value);
    void set(const std::string& key,const std::string& value);
    std::string get(const std::string& key,const std::string& fallback={})const;
    void backup(const std::filesystem::path& destination)const;
    bool clear_report(std::int64_t id);
};
}
