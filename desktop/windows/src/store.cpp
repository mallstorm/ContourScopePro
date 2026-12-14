#include "contour/store.hpp"
#include <sqlite3.h>
#include <memory>
#include <stdexcept>
namespace contour {
namespace {
struct Statement {
    sqlite3_stmt* p{}; sqlite3* db{};
    Statement(sqlite3* d,const char* sql):db(d) {if(sqlite3_prepare_v2(d,sql,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(d));}
    ~Statement(){sqlite3_finalize(p);}
    void text(int i,const std::string& v){if(sqlite3_bind_text(p,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
    void number(int i,std::int64_t v){if(sqlite3_bind_int64(p,i,v)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
    void done(){if(sqlite3_step(p)!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(db));}
    std::string column(int i)const{const auto* c=sqlite3_column_text(p,i);return c?reinterpret_cast<const char*>(c):"";}
};
std::string path_utf8(const std::filesystem::path& p){auto s=p.u8string();return {reinterpret_cast<const char*>(s.data()),s.size()};}
}
void Store::exec(const char* sql) {
    char* error=nullptr;
    if(sqlite3_exec(db_,sql,nullptr,nullptr,&error)!=SQLITE_OK){std::string e=error?error:"SQLite error";sqlite3_free(error);throw std::runtime_error(e);}
}
Store::Store(const std::filesystem::path& dir,bool ro):readonly_(ro) {
    if(!ro)std::filesystem::create_directories(dir);
    const auto path=path_utf8(dir/"contour.sqlite3");
    if(sqlite3_open_v2(path.c_str(),&db_,(ro?SQLITE_OPEN_READONLY:SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE)|SQLITE_OPEN_FULLMUTEX,nullptr)!=SQLITE_OK) {
        std::string e=db_?sqlite3_errmsg(db_):"SQLite open failed";sqlite3_close(db_);db_=nullptr;throw std::runtime_error(e);
    }
    try {
        sqlite3_busy_timeout(db_,3000);
        int schema=0;
        { Statement version(db_,"PRAGMA user_version");
        if(sqlite3_step(version.p)!=SQLITE_ROW)throw std::runtime_error("Cannot read schema version");
        schema=sqlite3_column_int(version.p,0); }
        if(schema>1)throw std::runtime_error("Database belongs to a newer Contour version");
        if(ro) {if(schema!=1)throw std::runtime_error("No readable Contour database");return;}
        exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;");
        exec("BEGIN IMMEDIATE; CREATE TABLE IF NOT EXISTS reports(id INTEGER PRIMARY KEY, state TEXT NOT NULL, payload TEXT NOT NULL);"
             "CREATE TABLE IF NOT EXISTS projects(id INTEGER PRIMARY KEY,name TEXT NOT NULL CHECK(length(name) BETWEEN 1 AND 160));"
             "CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY,value TEXT NOT NULL); PRAGMA user_version=1; COMMIT;");
        auto history=reports();
        for(auto& r:history) if(r.state==TaskState::running||r.state==TaskState::queued) {
            r.state=TaskState::interrupted;r.finished=utc_now();r.result="Process ended before a verified result";save(r);
        }
    } catch(...) {sqlite3_close(db_);db_=nullptr;throw;}
}
Store::~Store(){if(db_){if(!readonly_)sqlite3_wal_checkpoint_v2(db_,nullptr,SQLITE_CHECKPOINT_PASSIVE,nullptr,nullptr);sqlite3_close(db_);}}
void Store::save(Report& r) {
    if(readonly_)throw std::runtime_error("Data directory is read-only");
    exec("BEGIN IMMEDIATE");
    try {
        if(!r.id) {
            Statement s(db_,"INSERT INTO reports(state,payload) VALUES(?1,?2)");
            s.text(1,task_state_name(r.state));s.text(2,Json(r).dump());s.done();r.id=sqlite3_last_insert_rowid(db_);
        }
        Statement s(db_,"UPDATE reports SET state=?1,payload=?2 WHERE id=?3");
        s.text(1,task_state_name(r.state));s.text(2,Json(r).dump());s.number(3,r.id);s.done();exec("COMMIT");
    }catch(...){exec("ROLLBACK");throw;}
}
std::vector<Report> Store::reports()const {
    Statement s(db_,"SELECT payload FROM reports ORDER BY id DESC LIMIT 1000");
    std::vector<Report> out;int code;
    while((code=sqlite3_step(s.p))==SQLITE_ROW) {
        if(sqlite3_column_bytes(s.p,0)>4*1024*1024)throw std::runtime_error("Oversized report");
        out.push_back(Json::parse(s.column(0)).get<Report>());
    }
    if(code!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(db_));
    return out;
}
std::int64_t Store::add_project(const std::string& name) {
    auto n=trim(name);if(n.empty()||n.size()>160)throw std::invalid_argument("Project name limit: 160 UTF-8 bytes");
    if(readonly_)throw std::runtime_error("Read-only data");
    Statement s(db_,"INSERT INTO projects(name) VALUES(?1)");s.text(1,n);s.done();return sqlite3_last_insert_rowid(db_);
}
std::vector<std::pair<std::int64_t,std::string>> Store::projects()const {
    Statement s(db_,"SELECT id,name FROM projects ORDER BY id");std::vector<std::pair<std::int64_t,std::string>> out;int code;
    while((code=sqlite3_step(s.p))==SQLITE_ROW)out.emplace_back(sqlite3_column_int64(s.p,0),s.column(1));
    if(code!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(db_));return out;
}
void Store::set(const std::string& k,const std::string& v) {
    if(readonly_)return;
    Statement s(db_,"INSERT INTO settings(key,value) VALUES(?1,?2) ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    s.text(1,k);s.text(2,v);s.done();
}
std::string Store::get(const std::string& k,const std::string& fallback)const {
    Statement s(db_,"SELECT value FROM settings WHERE key=?1");s.text(1,k);
    return sqlite3_step(s.p)==SQLITE_ROW?s.column(0):fallback;
}
void Store::clear_report(std::int64_t id) {
    if(readonly_)throw std::runtime_error("Read-only data");
    Statement s(db_,"DELETE FROM reports WHERE id=?1 AND state NOT IN ('running','queued')");s.number(1,id);s.done();
}
void Store::backup(const std::filesystem::path& dest) const {
    if(std::filesystem::exists(dest))throw std::runtime_error("Backup destination already exists");
    sqlite3* output=nullptr;
    if(sqlite3_open_v2(path_utf8(dest).c_str(),&output,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr)!=SQLITE_OK) {sqlite3_close(output);throw std::runtime_error("Cannot create backup");}
    auto* backup=sqlite3_backup_init(output,"main",db_,"main");
    if(!backup){sqlite3_close(output);std::filesystem::remove(dest);throw std::runtime_error("Cannot start SQLite backup");}
    const auto code=sqlite3_backup_step(backup,-1);
    const auto finish=sqlite3_backup_finish(backup);sqlite3_close(output);
    if(code!=SQLITE_DONE||finish!=SQLITE_OK){std::filesystem::remove(dest);throw std::runtime_error("Backup did not complete");}
}
}
