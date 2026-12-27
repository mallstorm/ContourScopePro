#pragma once
#include "contour/dav_path.hpp"
#include "contour/domain.hpp"
#include <filesystem>
#include <stop_token>
#include <memory>
namespace contour {
struct DavReply {int status=0;std::uint64_t bytes=0;std::string detail;std::vector<DavEntry> entries;};
class DavClient {
    Url origin_;std::string root_,user_,password_;
public:
    DavClient(std::string input,std::string user,std::string password);
    ~DavClient();
    DavClient(const DavClient&)=delete;DavClient& operator=(const DavClient&)=delete;
    std::string origin()const{return origin_.origin();}
    bool secure()const{return origin_.secure();}
    const std::string& root()const{return root_;}
    DavReply list(std::string path,std::stop_token stop={})const;
    DavReply download(const DavEntry& entry,const std::filesystem::path& target,std::stop_token stop={})const;
    DavReply upload(std::string directory,const std::filesystem::path& local,std::stop_token stop={})const;
    DavReply mkdir(std::string directory,std::string name,std::stop_token stop={})const;
    DavReply rename(const DavEntry& entry,std::string name,std::stop_token stop={})const;
    DavReply remove(const DavEntry& entry,std::stop_token stop={})const;
};
std::vector<DavEntry> parse_dav_multistatus(const std::string& xml,const Url& origin,std::string directory);
}
