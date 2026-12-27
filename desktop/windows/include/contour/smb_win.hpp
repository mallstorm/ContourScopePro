#pragma once
#include "contour/smb_path.hpp"
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <string>
#include <vector>
namespace contour {
struct SmbEntry {std::string name; bool directory=false; std::uint64_t size=0,inode=0;std::uint64_t modified=0,modified_nsec=0;};
struct SmbListing {std::uint16_t dialect=0;std::string path;std::vector<SmbEntry> entries;unsigned omitted=0;};
class SmbClient{
    SmbEndpoint endpoint_;std::string password_;
public:
    SmbClient(SmbEndpoint endpoint,std::string password);
    ~SmbClient();
    SmbClient(const SmbClient&)=delete;SmbClient& operator=(const SmbClient&)=delete;
    SmbListing list(std::string relative,std::stop_token stop={})const;
    std::uint64_t upload(std::string directory,std::string name,const std::filesystem::path&,std::stop_token stop={})const;
    void mkdir(std::string directory,std::string name,std::stop_token stop={})const;
    void rename(std::string directory,const SmbEntry&,std::string new_name,std::stop_token stop={})const;
    void remove(std::string directory,const SmbEntry&,std::stop_token stop={})const;
    std::uint64_t download(std::string directory,const SmbEntry&,const std::filesystem::path&,std::stop_token stop={})const;
};
}
