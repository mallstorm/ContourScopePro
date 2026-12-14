#pragma once
#include "domain.hpp"
#include <filesystem>
struct sqlite3;
namespace contour {
class Store {
    sqlite3* db_{};
    bool readonly_{};
    void exec(const char* sql);
public:
    explicit Store(const std::filesystem::path& directory, bool readonly=false);
    ~Store();
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    bool readonly() const { return readonly_; }
    void save(Report& report);
    std::vector<Report> reports() const;
    std::int64_t add_project(const std::string& name);
    std::vector<std::pair<std::int64_t,std::string>> projects() const;
    void set(const std::string& key,const std::string& value);
    std::string get(const std::string& key,const std::string& fallback={}) const;
    void backup(const std::filesystem::path& destination) const;
    void clear_report(std::int64_t id);
};
}
