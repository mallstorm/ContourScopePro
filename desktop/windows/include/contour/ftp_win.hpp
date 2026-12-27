#pragma once
#include "contour/ftp_listing.hpp"
#include <filesystem>
#include <stop_token>
namespace contour {
class FtpClient{
    FtpSecurity security_;std::string origin_,user_,password_,root_;
    FtpListing require_mlsd(const std::string& directory,std::stop_token stop)const;
    FtpEntry require_entry(const FtpEntry& entry,std::stop_token stop)const;
    void require_absent(const std::string& directory,const std::string& name,std::stop_token stop)const;
public:
    FtpClient(FtpSecurity security,std::string host,unsigned short port,std::string user,std::string password,std::string root);
    ~FtpClient();FtpClient(const FtpClient&)=delete;FtpClient& operator=(const FtpClient&)=delete;
    const std::string& root()const{return root_;}
    const std::string& origin()const{return origin_;}
    FtpSecurity security()const{return security_;}
    FtpListing list(std::string directory,std::stop_token stop={})const;
    std::uint64_t download(const FtpEntry&,const std::filesystem::path&,std::stop_token stop={})const;
    std::uint64_t upload(std::string directory,const std::filesystem::path&,std::stop_token stop={})const;
    void mkdir(std::string directory,std::string name,std::stop_token stop={})const;
    void rename(const FtpEntry&,std::string name,std::stop_token stop={})const;
    void remove(const FtpEntry&,std::stop_token stop={})const;
};
}
