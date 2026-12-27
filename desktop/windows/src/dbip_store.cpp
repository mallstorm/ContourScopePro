#include "contour/dbip_store.hpp"
#include <sqlite3.h>
#include <algorithm>
#include <charconv>
#include <cstring>
#include <cmath>
#include <stdexcept>
namespace contour {
namespace {
std::string u8path(const std::filesystem::path& p){auto u=p.u8string();return std::string(reinterpret_cast<const char*>(u.data()),u.size());}
void check_stop(const std::stop_token& stop){if(stop.stop_requested())throw std::runtime_error("Импорт DB-IP остановлен");}
struct Db{
    sqlite3* p=nullptr;
    Db(const std::filesystem::path& path,int flags){
        auto text=u8path(path);if(sqlite3_open_v2(text.c_str(),&p,flags|SQLITE_OPEN_NOMUTEX|SQLITE_OPEN_NOFOLLOW,nullptr)!=SQLITE_OK){if(p)sqlite3_close(p);p=nullptr;throw std::runtime_error("Не удалось открыть базу DB-IP");}
        sqlite3_extended_result_codes(p,1);sqlite3_busy_timeout(p,1500);
        try{sqlite3_db_config(p,SQLITE_DBCONFIG_DEFENSIVE,1,nullptr);sql("PRAGMA trusted_schema=OFF; PRAGMA cache_size=-8192;");}catch(...){sqlite3_close(p);p=nullptr;throw;}
    }
    ~Db(){if(p)sqlite3_close(p);}
    Db(const Db&)=delete;
    void sql(const char* text){if(sqlite3_exec(p,text,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error("Ошибка SQLite при обработке DB-IP");}
    void stop(const std::stop_token& token){sqlite3_progress_handler(p,2048,[](void* p)->int{return static_cast<const std::stop_token*>(p)->stop_requested()?1:0;},const_cast<std::stop_token*>(&token));}
};
struct Statement {
    sqlite3_stmt* p=nullptr;
    Statement(Db& db,const char* sql){if(sqlite3_prepare_v2(db.p,sql,-1,&p,nullptr)!=SQLITE_OK){if(p)sqlite3_finalize(p);throw std::runtime_error("Некорректная структура DB-IP");}}
    ~Statement(){if(p)sqlite3_finalize(p);}
    void bind(int index,const std::string& text){if(sqlite3_bind_text(p,index,text.c_str(),static_cast<int>(text.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    void bind(int index,std::int64_t value){if(sqlite3_bind_int64(p,index,value)!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    void key(int index,const DbIpKey& value){if(sqlite3_bind_blob(p,index,value.bytes.data(),16,SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    void number(int index,const std::optional<double>& value){if((value?sqlite3_bind_double(p,index,*value):sqlite3_bind_null(p,index))!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    void null(int index){if(sqlite3_bind_null(p,index)!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    bool row(){auto r=sqlite3_step(p);if(r==SQLITE_ROW)return true;if(r==SQLITE_DONE)return false;throw std::runtime_error("Ошибка или отмена операции DB-IP");}
    void execute(){if(row())throw std::runtime_error("Некорректная команда DB-IP");if(sqlite3_reset(p)!=SQLITE_OK||sqlite3_clear_bindings(p)!=SQLITE_OK)throw std::runtime_error("Ошибка DB-IP");}
    std::string text(int n){auto v=sqlite3_column_text(p,n);auto size=sqlite3_column_bytes(p,n);if(!v||size<0||size>4096)return {};return std::string(reinterpret_cast<const char*>(v),size);}
};
const char* kind_text(DbIpKind kind){return kind==DbIpKind::city?"city":"asn";}
std::string meta(Db& db,const char* name){Statement s(db,"SELECT value FROM metadata WHERE name=?");s.bind(1,std::string(name));if(!s.row())throw std::runtime_error("Метаданные DB-IP отсутствуют");return s.text(0);}
void validate(Db& db,bool full){
    Statement check(db,full?"PRAGMA integrity_check":"PRAGMA quick_check");if(!check.row()||check.text(0)!="ok"||check.row())throw std::runtime_error("База DB-IP не прошла проверку целостности");
}
DbIpStatus status(Db& db,DbIpKind expected){
    if(meta(db,"schema")!="1"||meta(db,"kind")!=kind_text(expected))throw std::runtime_error("Неверный тип базы DB-IP");
    auto count=meta(db,"rows");std::uint64_t rows=0;auto [last,ec]=std::from_chars(count.data(),count.data()+count.size(),rows);if(ec!=std::errc{}||last!=count.data()+count.size()||!rows||rows>12000000)throw std::runtime_error("Некорректный размер базы DB-IP");
    return DbIpStatus{expected,meta(db,"source"),rows};
}
DbIpRow read(Statement& s){
    DbIpRow r;r.first.family=r.last.family=sqlite3_column_int(s.p,0);if(r.first.family!=4&&r.first.family!=6)throw std::runtime_error("Неверный диапазон DB-IP");
    for(int i=1;i<=2;++i){auto v=sqlite3_column_blob(s.p,i);if(!v||sqlite3_column_bytes(s.p,i)!=16)throw std::runtime_error("Неверный диапазон DB-IP");std::memcpy((i==1?r.first.bytes:r.last.bytes).data(),v,16);}
    if(r.last.bytes<r.first.bytes)throw std::runtime_error("Неверный диапазон DB-IP");
    r.continent=s.text(3);r.country=s.text(4);r.region=s.text(5);r.city=s.text(6);
    if(sqlite3_column_type(s.p,7)!=SQLITE_NULL)r.latitude=sqlite3_column_double(s.p,7);if(sqlite3_column_type(s.p,8)!=SQLITE_NULL)r.longitude=sqlite3_column_double(s.p,8);
    if((r.latitude&&(!std::isfinite(*r.latitude)||*r.latitude<-90||*r.latitude>90))||(r.longitude&&(!std::isfinite(*r.longitude)||*r.longitude<-180||*r.longitude>180)))throw std::runtime_error("Неверные координаты DB-IP");
    if(sqlite3_column_type(s.p,9)!=SQLITE_NULL){auto n=sqlite3_column_int64(s.p,9);if(n<=0||n>4294967295LL)throw std::runtime_error("Неверный ASN");r.asn=static_cast<std::uint32_t>(n);}r.provider=s.text(10);return r;
}
std::string prefix(std::string v){if(v.size()>256||v.find('\0')!=std::string::npos)throw std::invalid_argument("DB-IP: фильтр слишком длинный");std::string out;for(char c:v){if(c=='%'||c=='_'||c=='\\')out+='\\';out+=c;}return out+"%";}
}
DbIpStatus build_dbip_staging(const std::filesystem::path& file,DbIpKind kind,std::istream& input,std::string source,std::stop_token stop,DbIpProgress progress){
    if(source.empty()||source.size()>64||!file.is_absolute()||std::filesystem::exists(file))throw std::invalid_argument("Требуется новая временная база DB-IP");
    check_stop(stop);
    // No old database is opened for writing. A failed caller-owned staging file is removed after all handles close.
    try{
        Db db(file,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE);db.stop(stop);
        db.sql("PRAGMA page_size=4096; PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL; PRAGMA temp_store=FILE;");
        db.sql(kind==DbIpKind::city?"PRAGMA max_page_count=786432":"PRAGMA max_page_count=131072");
        db.sql("CREATE TABLE metadata(name TEXT PRIMARY KEY,value TEXT NOT NULL) WITHOUT ROWID; CREATE TABLE ranges(family INTEGER NOT NULL,first BLOB NOT NULL,last BLOB NOT NULL,continent TEXT NOT NULL,country TEXT NOT NULL,region TEXT NOT NULL,city TEXT NOT NULL,latitude REAL,longitude REAL,asn INTEGER,provider TEXT NOT NULL,CHECK(family IN(4,6)),CHECK(length(first)=16 AND length(last)=16 AND first<=last),PRIMARY KEY(family,first)) WITHOUT ROWID;");
        Statement insert(db,"INSERT INTO ranges VALUES(?,?,?,?,?,?,?,?,?,?,?)");std::uint64_t count=0;bool initial=true;const std::uint64_t limit=kind==DbIpKind::city?12000000:2000000;
        db.sql("BEGIN IMMEDIATE");
        while(auto fields=dbip_csv_record(input)){
            check_stop(stop);if(initial){initial=false;if(dbip_header(kind,*fields))continue;}
            if(fields->size()==1&&trim(fields->front()).empty())continue;
            if(count>=limit)throw std::runtime_error("DB-IP: превышен предел числа диапазонов");
            auto row=dbip_row(kind,std::move(*fields));insert.bind(1,row.first.family);insert.key(2,row.first);insert.key(3,row.last);
            insert.bind(4,row.continent);insert.bind(5,row.country);insert.bind(6,row.region);insert.bind(7,row.city);insert.number(8,row.latitude);insert.number(9,row.longitude);
            if(row.asn)insert.bind(10,static_cast<std::int64_t>(*row.asn));else insert.null(10);insert.bind(11,row.provider);insert.execute();++count;
            if(count%10000==0){db.sql("COMMIT; BEGIN IMMEDIATE");if(progress)progress(count,"Временная база DB-IP");}
        }
        db.sql("COMMIT");check_stop(stop);if(!count)throw std::runtime_error("DB-IP: файл не содержит диапазонов");
        if(progress)progress(count,"Проверка непересечения диапазонов");
        {Statement ranges(db,"SELECT 1 FROM (SELECT first,LAG(last) OVER(PARTITION BY family ORDER BY first) AS previous FROM ranges) WHERE previous>=first LIMIT 1");if(ranges.row())throw std::runtime_error("DB-IP: диапазоны пересекаются");}
        check_stop(stop);if(progress)progress(count,"Создание поисковых индексов");
        if(kind==DbIpKind::city){db.sql("CREATE INDEX place_search ON ranges(country COLLATE NOCASE,region COLLATE NOCASE,city COLLATE NOCASE);");}
        else db.sql("CREATE INDEX asn_search ON ranges(asn); CREATE INDEX provider_search ON ranges(provider COLLATE NOCASE);");
        Statement write(db,"INSERT INTO metadata VALUES(?,?)");for(auto [k,v]:std::vector<std::pair<std::string,std::string>>{{"schema","1"},{"kind",kind_text(kind)},{"rows",std::to_string(count)},{"source",source}}){write.bind(1,k);write.bind(2,v);write.execute();}
        check_stop(stop);if(progress)progress(count,"Проверка целостности");validate(db,false);check_stop(stop);return status(db,kind);
    }catch(...){std::error_code error;std::filesystem::remove(file,error);throw;}
}
DbIpStatus dbip_status(const std::filesystem::path& file,DbIpKind kind,bool full,std::stop_token stop){Db db(file,SQLITE_OPEN_READONLY);db.stop(stop);auto result=status(db,kind);if(full){validate(db,true);Statement count(db,"SELECT count(*) FROM ranges");if(!count.row()||sqlite3_column_int64(count.p,0)!=static_cast<sqlite3_int64>(result.rows))throw std::runtime_error("DB-IP: число диапазонов не совпадает");}return result;}
std::optional<DbIpRow> dbip_lookup(const std::filesystem::path& file,DbIpKind kind,const DbIpKey& key){
    Db db(file,SQLITE_OPEN_READONLY);(void)status(db,kind);
    Statement s(db,"SELECT family,first,last,continent,country,region,city,latitude,longitude,asn,provider FROM ranges WHERE family=? AND first<=? ORDER BY first DESC LIMIT 1");s.bind(1,key.family);s.key(2,key);
    if(!s.row())return {};auto row=read(s);if(row.last.bytes<key.bytes)return {};return row;
}
std::vector<DbIpRow> dbip_search(const std::filesystem::path& file,DbIpKind kind,const DbIpSearch& q,std::stop_token stop){
    if(!q.limit||q.limit>100||q.offset>10000)throw std::invalid_argument("DB-IP: предел страницы 100");
    Db db(file,SQLITE_OPEN_READONLY);db.stop(stop);(void)status(db,kind);
    std::string sql="SELECT family,first,last,continent,country,region,city,latitude,longitude,asn,provider FROM ranges WHERE ";
    std::vector<std::string> args;
    if(kind==DbIpKind::city){if(q.country.size()!=2)throw std::invalid_argument("Укажите двухбуквенный код страны");sql+="country=? COLLATE NOCASE";args.push_back(q.country);if(!q.region.empty()){sql+=" AND region LIKE ? ESCAPE '\\' COLLATE NOCASE";args.push_back(prefix(q.region));}if(!q.city.empty()){sql+=" AND city LIKE ? ESCAPE '\\' COLLATE NOCASE";args.push_back(prefix(q.city));}sql+=" ORDER BY country COLLATE NOCASE,region COLLATE NOCASE,city COLLATE NOCASE,family,first";}
    else{if(q.asn){sql+="asn=?";args.push_back(std::to_string(*q.asn));}else{if(q.provider.empty())throw std::invalid_argument("Укажите ASN или начало названия провайдера");sql+="provider LIKE ? ESCAPE '\\' COLLATE NOCASE";args.push_back(prefix(q.provider));}sql+=" ORDER BY "+std::string(q.asn?"asn,family,first":"provider COLLATE NOCASE,family,first");}
    sql+=" LIMIT ? OFFSET ?";Statement s(db,sql.c_str());int i=1;for(auto& arg:args)s.bind(i++,arg);s.bind(i++,q.limit);s.bind(i,q.offset);std::vector<DbIpRow> result;while(s.row()){check_stop(stop);result.push_back(read(s));}return result;
}
}
