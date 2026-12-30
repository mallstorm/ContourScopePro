#include "contour/store.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <stdexcept>
namespace contour {
namespace {
struct Statement {
    sqlite3_stmt* p{};sqlite3* db{};
    Statement(sqlite3* d,const char* sql):db(d){if(sqlite3_prepare_v2(d,sql,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(d));}
    ~Statement(){sqlite3_finalize(p);}
    void text(int i,const std::string& v){if(sqlite3_bind_text(p,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
    void number(int i,std::int64_t v){if(sqlite3_bind_int64(p,i,v)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
    void key(int i,const std::string& v){if(v.empty())sqlite3_bind_null(p,i);else text(i,v);}
    void done(){if(sqlite3_step(p)!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(db));}
    std::string column(int i)const{const auto* c=sqlite3_column_text(p,i);return c?reinterpret_cast<const char*>(c):"";}
};
std::string path_utf8(const std::filesystem::path& p){auto s=p.u8string();return {reinterpret_cast<const char*>(s.data()),s.size()};}
int schema_version(sqlite3* db){Statement s(db,"PRAGMA user_version");if(sqlite3_step(s.p)!=SQLITE_ROW)throw std::runtime_error("Cannot read schema version");return sqlite3_column_int(s.p,0);}
std::vector<Report> rows(Statement& s) {
    std::vector<Report> out;int code;
    while((code=sqlite3_step(s.p))==SQLITE_ROW) {
        if(sqlite3_column_bytes(s.p,0)>4*1024*1024)throw std::runtime_error("Oversized report");
        out.push_back(Json::parse(s.column(0)).get<Report>());
    }
    if(code!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(s.db));return out;
}
}
void Store::exec(const char* sql) {
    char* error=nullptr;
    if(sqlite3_exec(db_,sql,nullptr,nullptr,&error)!=SQLITE_OK){std::string e=error?error:"SQLite error";sqlite3_free(error);throw std::runtime_error(e);}
}
Store::Store(const std::filesystem::path& dir,bool ro,bool recover_interrupted):readonly_(ro) {
    if(!ro)std::filesystem::create_directories(dir);
    if(sqlite3_open_v2(path_utf8(dir/"contour.sqlite3").c_str(),&db_,(ro?SQLITE_OPEN_READONLY:SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE)|SQLITE_OPEN_FULLMUTEX,nullptr)!=SQLITE_OK) {
        std::string e=db_?sqlite3_errmsg(db_):"SQLite open failed";sqlite3_close(db_);db_=nullptr;throw std::runtime_error(e);
    }
    try {
        sqlite3_busy_timeout(db_,3000);int schema=schema_version(db_);
        if(schema>2)throw std::runtime_error("Database belongs to a newer Contour version");
        if(ro){if(schema<1)throw std::runtime_error("No readable Contour database");return;}
        if(schema==1) {
            auto name="contour-before-schema2-"+std::to_string(std::chrono::system_clock::now().time_since_epoch().count())+".sqlite3";
            backup(dir/name);
        }
        exec("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; PRAGMA foreign_keys=ON;");
        exec("BEGIN IMMEDIATE");
        try {
            schema=schema_version(db_);
            if(schema==0)exec("CREATE TABLE reports(id INTEGER PRIMARY KEY,state TEXT NOT NULL,payload TEXT NOT NULL,parent_id INTEGER NOT NULL DEFAULT 0,batch_index INTEGER NOT NULL DEFAULT 0,source_key TEXT);"
                "CREATE TABLE projects(id INTEGER PRIMARY KEY,name TEXT NOT NULL CHECK(length(name) BETWEEN 1 AND 160),source_key TEXT,import_payload TEXT);"
                "CREATE TABLE settings(key TEXT PRIMARY KEY,value TEXT NOT NULL);");
            else if(schema==1)exec("ALTER TABLE reports ADD COLUMN parent_id INTEGER NOT NULL DEFAULT 0;ALTER TABLE reports ADD COLUMN batch_index INTEGER NOT NULL DEFAULT 0;ALTER TABLE reports ADD COLUMN source_key TEXT;"
                "ALTER TABLE projects ADD COLUMN source_key TEXT;ALTER TABLE projects ADD COLUMN import_payload TEXT;");
            exec("CREATE UNIQUE INDEX IF NOT EXISTS reports_source ON reports(source_key) WHERE source_key IS NOT NULL;"
                "CREATE UNIQUE INDEX IF NOT EXISTS reports_batch ON reports(parent_id,batch_index) WHERE parent_id>0;"
                "CREATE UNIQUE INDEX IF NOT EXISTS projects_source ON projects(source_key) WHERE source_key IS NOT NULL;PRAGMA user_version=2;COMMIT;");
        }catch(...){exec("ROLLBACK");throw;}
        if(!recover_interrupted)return; // Same process background cache writer, not a process startup.
        std::vector<Report> interrupted;
        {Statement s(db_,"SELECT payload FROM reports WHERE state IN ('queued','running')");interrupted=rows(s);}
        for(auto& r:interrupted){r.state=TaskState::interrupted;r.finished=utc_now();r.result="Process ended before a verified result";save(r);}
    }catch(...){sqlite3_close(db_);db_=nullptr;throw;}
}
Store::~Store(){if(db_){if(!readonly_)sqlite3_wal_checkpoint_v2(db_,nullptr,SQLITE_CHECKPOINT_PASSIVE,nullptr,nullptr);sqlite3_close(db_);}}
void Store::save_row(Report& r) {
    if(r.source_key.size()>4096||r.batch_index>32||r.units_total>32||r.units_done>r.units_total)throw std::invalid_argument("Invalid report metadata");
    if(!r.id&&!r.source_key.empty()){Statement s(db_,"SELECT id FROM reports WHERE source_key=?1");s.text(1,r.source_key);if(sqlite3_step(s.p)==SQLITE_ROW)r.id=sqlite3_column_int64(s.p,0);}
    if(!r.id&&r.parent_id>0){Statement s(db_,"SELECT id FROM reports WHERE parent_id=?1 AND batch_index=?2");s.number(1,r.parent_id);s.number(2,static_cast<std::int64_t>(r.batch_index));if(sqlite3_step(s.p)==SQLITE_ROW)r.id=sqlite3_column_int64(s.p,0);}
    auto payload=Json(r).dump();if(payload.size()>4u*1024u*1024u)throw std::invalid_argument("Report storage limit");
    if(!r.id){Statement s(db_,"INSERT INTO reports(state,payload,parent_id,batch_index,source_key) VALUES(?1,?2,?3,?4,?5)");
        s.text(1,task_state_name(r.state));s.text(2,payload);s.number(3,r.parent_id);s.number(4,static_cast<std::int64_t>(r.batch_index));s.key(5,r.source_key);s.done();r.id=sqlite3_last_insert_rowid(db_);}
    Statement s(db_,"UPDATE reports SET state=?1,payload=?2,parent_id=?3,batch_index=?4,source_key=?5 WHERE id=?6");
    s.text(1,task_state_name(r.state));s.text(2,Json(r).dump());s.number(3,r.parent_id);s.number(4,static_cast<std::int64_t>(r.batch_index));s.key(5,r.source_key);s.number(6,r.id);s.done();
}
void Store::save(Report& r) {
    if(readonly_)throw std::runtime_error("Data directory is read-only");
    auto old=r.id;exec("BEGIN IMMEDIATE");try{save_row(r);exec("COMMIT");}catch(...){r.id=old;exec("ROLLBACK");throw;}
}
void Store::save_batch(Report& parent,std::vector<Report>& children) {
    if(readonly_)throw std::runtime_error("Data directory is read-only");
    if(children.size()>32||parent.parent_id!=0)throw std::invalid_argument("Invalid batch");
    auto old_parent=parent;auto old_children=children;exec("BEGIN IMMEDIATE");
    try {
        save_row(parent);
        for(auto& child:children){if(child.batch_index==0||child.batch_index>parent.units_total)throw std::invalid_argument("Invalid child index");child.parent_id=parent.id;save_row(child);}
        exec("COMMIT");
    }catch(...){parent=std::move(old_parent);children=std::move(old_children);exec("ROLLBACK");throw;}
}
std::vector<Report> Store::reports(std::size_t limit,std::size_t offset,ReportList mode)const {
    if(limit==0||limit>1000||offset>1000000)throw std::invalid_argument("Invalid history page");
    const char* query="SELECT payload FROM reports ORDER BY id DESC LIMIT ?1 OFFSET ?2";
    if(mode==ReportList::final_top)query=schema_version(db_)>=2?
        "SELECT payload FROM reports WHERE parent_id=0 AND state NOT IN ('queued','running') ORDER BY id DESC LIMIT ?1 OFFSET ?2":
        "SELECT payload FROM reports WHERE state NOT IN ('queued','running') ORDER BY id DESC LIMIT ?1 OFFSET ?2";
    Statement s(db_,query);s.number(1,static_cast<std::int64_t>(limit));s.number(2,static_cast<std::int64_t>(offset));return rows(s);
}
std::optional<Report> Store::report(std::int64_t id)const {
    Statement s(db_,"SELECT payload FROM reports WHERE id=?1");s.number(1,id);auto found=rows(s);if(found.empty())return {};return found.front();
}
std::vector<Report> Store::children(std::int64_t parent)const {
    // Read-only schema-1 databases have no batch rows.
    if(schema_version(db_)<2)return {};
    Statement s(db_,"SELECT payload FROM reports WHERE parent_id=?1 ORDER BY batch_index LIMIT 32");s.number(1,parent);return rows(s);
}
std::int64_t Store::add_project(const std::string& name) {
    auto n=trim(name);if(n.empty()||n.size()>160)throw std::invalid_argument("Project name limit: 160 UTF-8 bytes");
    if(readonly_)throw std::runtime_error("Read-only data");Statement s(db_,"INSERT INTO projects(name) VALUES(?1)");s.text(1,n);s.done();return sqlite3_last_insert_rowid(db_);
}
std::vector<std::pair<std::int64_t,std::string>> Store::projects(std::size_t limit,std::size_t offset,const std::string& search)const {
    if(limit==0||limit>1000||offset>1000000||search.size()>512)throw std::invalid_argument("Invalid project page or search");
    Statement s(db_,"SELECT id,name FROM projects WHERE ?3='' OR instr(name,?3)>0 OR instr(lower(name),lower(?3))>0 ORDER BY id LIMIT ?1 OFFSET ?2");s.number(1,static_cast<std::int64_t>(limit));s.number(2,static_cast<std::int64_t>(offset));s.text(3,search);std::vector<std::pair<std::int64_t,std::string>> out;int code;
    while((code=sqlite3_step(s.p))==SQLITE_ROW)out.emplace_back(sqlite3_column_int64(s.p,0),s.column(1));
    if(code!=SQLITE_DONE)throw std::runtime_error(sqlite3_errmsg(db_));return out;
}
std::int64_t Store::project_count(const std::string& search)const{
    if(search.size()>512)throw std::invalid_argument("Invalid project search");Statement s(db_,"SELECT COUNT(*) FROM projects WHERE ?1='' OR instr(name,?1)>0 OR instr(lower(name),lower(?1))>0");s.text(1,search);if(sqlite3_step(s.p)!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(db_));return sqlite3_column_int64(s.p,0);
}
StoreSummary Store::summary()const{
    StoreSummary result;const auto schema=schema_version(db_);
    if(schema>=2){Statement p(db_,"SELECT COUNT(*),COALESCE(SUM(CASE WHEN source_key IS NULL THEN 1 ELSE 0 END),0),COALESCE(SUM(CASE WHEN source_key IS NOT NULL THEN 1 ELSE 0 END),0),COALESCE(SUM(length(CAST(import_payload AS BLOB))),0) FROM projects");if(sqlite3_step(p.p)!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(db_));result.projects=sqlite3_column_int64(p.p,0);result.local_projects=sqlite3_column_int64(p.p,1);result.imported_projects=sqlite3_column_int64(p.p,2);result.project_payload_bytes=sqlite3_column_int64(p.p,3);
        Statement r(db_,"SELECT COUNT(*),COALESCE(SUM(CASE WHEN parent_id=0 THEN 1 ELSE 0 END),0),COALESCE(SUM(CASE WHEN parent_id>0 THEN 1 ELSE 0 END),0),COALESCE(SUM(CASE WHEN source_key IS NOT NULL THEN 1 ELSE 0 END),0),COALESCE(SUM(length(CAST(payload AS BLOB))),0),COALESCE(SUM(CASE WHEN parent_id=0 AND state NOT IN ('queued','running') THEN 1 ELSE 0 END),0) FROM reports");if(sqlite3_step(r.p)!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(db_));result.report_rows=sqlite3_column_int64(r.p,0);result.root_reports=sqlite3_column_int64(r.p,1);result.batch_children=sqlite3_column_int64(r.p,2);result.imported_reports=sqlite3_column_int64(r.p,3);result.report_payload_bytes=sqlite3_column_int64(r.p,4);result.final_reports=sqlite3_column_int64(r.p,5);
    }else{result.projects=result.local_projects=project_count();Statement r(db_,"SELECT COUNT(*),COALESCE(SUM(length(CAST(payload AS BLOB))),0),COALESCE(SUM(CASE WHEN state NOT IN ('queued','running') THEN 1 ELSE 0 END),0) FROM reports");if(sqlite3_step(r.p)!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(db_));result.report_rows=result.root_reports=sqlite3_column_int64(r.p,0);result.report_payload_bytes=sqlite3_column_int64(r.p,1);result.final_reports=sqlite3_column_int64(r.p,2);}
    return result;
}
std::optional<ProjectMetadata> Store::project_metadata(std::int64_t id)const{
    if(schema_version(db_)<2){auto name=project_name(id);if(!name)return {};return ProjectMetadata{id,*name,"Windows",0};}
    Statement p(db_,"SELECT name,source_key IS NOT NULL,COALESCE(length(CAST(import_payload AS BLOB)),0) FROM projects WHERE id=?1");p.number(1,id);auto code=sqlite3_step(p.p);if(code==SQLITE_DONE)return {};if(code!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(db_));return ProjectMetadata{id,p.column(0),sqlite3_column_int(p.p,1)?"Android":"Windows",sqlite3_column_int64(p.p,2)};
}
Json Store::project_export(std::int64_t id)const{
    auto info=project_metadata(id);if(!info)throw std::runtime_error("Project not found");Json imported;
    if(info->origin=="Android"){Statement p(db_,"SELECT import_payload FROM projects WHERE id=?1");p.number(1,id);if(sqlite3_step(p.p)!=SQLITE_ROW)throw std::runtime_error("Project not found");const auto payload=p.column(0);if(!payload.empty())imported=Json::parse(payload);}
    return Json{{"format","contour-project-metadata-v1"},{"local_id",id},{"origin",info->origin},{"import_metadata_bytes",info->payload_bytes},{"metadata",sanitize_project_metadata_export(info->name,imported)}};
}
std::optional<std::string> Store::project_name(std::int64_t id)const {
    Statement query(db_,"SELECT name FROM projects WHERE id=?1");query.number(1,id);
    if(sqlite3_step(query.p)!=SQLITE_ROW)return {};
    return query.column(0);
}
std::string Store::project_origin(std::int64_t id)const {
    if(schema_version(db_)<2)return project_name(id)?"Windows":"—";
    Statement source(db_,"SELECT source_key IS NOT NULL FROM projects WHERE id=?1");source.number(1,id);if(sqlite3_step(source.p)!=SQLITE_ROW)return "—";return sqlite3_column_int(source.p,0)?"Android":"Windows";
}
std::string Store::project_details(std::int64_t id)const {
    if(schema_version(db_)<2){Statement s(db_,"SELECT name FROM projects WHERE id=?1");s.number(1,id);return sqlite3_step(s.p)==SQLITE_ROW?s.column(0):"Project not found";}
    Statement s(db_,"SELECT name,import_payload FROM projects WHERE id=?1");s.number(1,id);
    if(sqlite3_step(s.p)!=SQLITE_ROW)return "Project not found";
    auto payload=s.column(1);return payload.empty()?s.column(0)+"\r\nLocal Windows project":Json::parse(payload).dump(2);
}
ImportReceipt Store::import_android(const AndroidImportPlan& plan) {
    if(readonly_)throw std::runtime_error("Read-only data");
    if(plan.projects.size()+plan.reports.size()>5000)throw std::invalid_argument("Restore row limit: 5000");
    ImportReceipt receipt;exec("BEGIN IMMEDIATE");
    try {
        for(const auto& p:plan.projects) {
            if(p.name.empty()||p.name.size()>160||p.source_key.empty()||p.source_key.size()>4096||p.payload.size()>4096)throw std::invalid_argument("Invalid imported project");
            Statement s(db_,"INSERT OR IGNORE INTO projects(name,source_key,import_payload) VALUES(?1,?2,?3)");s.text(1,p.name);s.text(2,p.source_key);s.text(3,p.payload);s.done();
            if(sqlite3_changes(db_))++receipt.projects_added;else ++receipt.duplicates;
        }
        for(auto r:plan.reports) {
            if(r.source_key.empty()||r.state!=TaskState::completed||r.result!="imported_history")throw std::invalid_argument("Invalid imported history");
            Statement exists(db_,"SELECT id FROM reports WHERE source_key=?1");exists.text(1,r.source_key);
            if(sqlite3_step(exists.p)==SQLITE_ROW){++receipt.duplicates;continue;}
            save_row(r);++receipt.reports_added;
        }
        exec("COMMIT");return receipt;
    }catch(...){exec("ROLLBACK");throw;}
}
bool Store::persist_route_recovery_baseline(const std::filesystem::path& directory,const std::string& receipt){
    if(receipt.empty()||receipt.size()>4096)return false;sqlite3* db=nullptr;
    if(sqlite3_open_v2(path_utf8(directory/"contour.sqlite3").c_str(),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX,nullptr)!=SQLITE_OK){if(db)sqlite3_close(db);return false;}
    struct Close{sqlite3* db;~Close(){sqlite3_close(db);}} close{db};sqlite3_busy_timeout(db,3000);
    auto command=[&](const char* sql){return sqlite3_exec(db,sql,nullptr,nullptr,nullptr)==SQLITE_OK;};
    if(!command("PRAGMA synchronous=FULL")||!command("BEGIN IMMEDIATE"))return false;
    try{
        if(schema_version(db)!=2){command("ROLLBACK");return false;}
        {Statement q(db,"SELECT value FROM settings WHERE key='system-route-pending-v1'");if(sqlite3_step(q.p)!=SQLITE_ROW||q.column(0)!="1"){command("ROLLBACK");return false;}}
        {Statement q(db,"INSERT INTO settings(key,value) VALUES('system-route-recovery-v1',?1) ON CONFLICT(key) DO UPDATE SET value=excluded.value");q.text(1,receipt);q.done();}
        if(!command("COMMIT")){command("ROLLBACK");return false;}return true;
    }catch(...){command("ROLLBACK");return false;}
}
std::optional<std::string> Store::setting_value(const std::string& k)const {
    Statement s(db_,"SELECT value FROM settings WHERE key=?1");s.text(1,k);const int rc=sqlite3_step(s.p);if(rc==SQLITE_DONE)return {};if(rc!=SQLITE_ROW||sqlite3_column_type(s.p,0)!=SQLITE_TEXT)throw std::runtime_error("Cannot read exact text setting");const auto* data=sqlite3_column_text(s.p,0);const int bytes=sqlite3_column_bytes(s.p,0);if(!data||bytes<0||bytes>4*1024*1024)throw std::runtime_error("Invalid exact setting size");return std::string(reinterpret_cast<const char*>(data),static_cast<std::size_t>(bytes));
}
bool Store::compare_exchange_setting(const std::string& k,const std::optional<std::string>& expected,const std::string& value){
    if(readonly_)throw std::runtime_error("Read-only data");if(value.size()>4*1024*1024||(expected&&expected->size()>4*1024*1024))throw std::runtime_error("Oversized exact setting");
    exec("BEGIN IMMEDIATE");try{if(setting_value(k)!=expected){exec("ROLLBACK");return false;}set(k,value);exec("COMMIT");return true;}catch(...){exec("ROLLBACK");throw;}
}
void Store::set(const std::string& k,const std::string& v) {
    if(readonly_)return;Statement s(db_,"INSERT INTO settings(key,value) VALUES(?1,?2) ON CONFLICT(key) DO UPDATE SET value=excluded.value");s.text(1,k);s.text(2,v);s.done();
}
std::string Store::get(const std::string& k,const std::string& fallback)const {
    Statement s(db_,"SELECT value FROM settings WHERE key=?1");s.text(1,k);return sqlite3_step(s.p)==SQLITE_ROW?s.column(0):fallback;
}
bool Store::clear_report(std::int64_t id) {
    if(readonly_)throw std::runtime_error("Read-only data");
    exec("BEGIN IMMEDIATE");
    try {
        Statement active(db_,"SELECT 1 FROM reports WHERE (id=?1 OR parent_id=?1 OR id=(SELECT parent_id FROM reports WHERE id=?1)) AND state IN ('queued','running') LIMIT 1");active.number(1,id);
        if(sqlite3_step(active.p)==SQLITE_ROW){exec("ROLLBACK");return false;}
        Statement s(db_,"DELETE FROM reports WHERE id=?1 OR parent_id=?1");s.number(1,id);s.done();auto count=sqlite3_changes(db_);exec("COMMIT");return count!=0;
    }catch(...){exec("ROLLBACK");throw;}
}
void Store::backup(const std::filesystem::path& dest)const {
    if(std::filesystem::exists(dest))throw std::runtime_error("Backup destination already exists");
    sqlite3* output=nullptr;
    if(sqlite3_open_v2(path_utf8(dest).c_str(),&output,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE,nullptr)!=SQLITE_OK){sqlite3_close(output);throw std::runtime_error("Cannot create backup");}
    auto* b=sqlite3_backup_init(output,"main",db_,"main");
    if(!b){sqlite3_close(output);std::filesystem::remove(dest);throw std::runtime_error("Cannot start SQLite backup");}
    const auto code=sqlite3_backup_step(b,-1),finish=sqlite3_backup_finish(b);sqlite3_close(output);
    if(code!=SQLITE_DONE||finish!=SQLITE_OK){std::filesystem::remove(dest);throw std::runtime_error("Backup did not complete");}
}
}
